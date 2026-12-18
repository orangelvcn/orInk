#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1_3.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>
#include <memory>
#include <deque>
#include <string>
#include <cmath>
#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace ink {

struct Pt {
    float x = 0.0f;
    float y = 0.0f;
};

struct InkSample {
    float x = 0.0f;
    float y = 0.0f;
    float r = 1.5f; // world-space radius (half width)
};

enum class ToolKind : int {
    Pen = 0,
    Highlighter = 1,
    Eraser = 2,
    Lasso = 3,
    Hand = 4,
};

enum class PaperKind : int {
    Grid = 0,
    Lines = 1,
    Dots = 2,
    Plain = 3,
};

struct PenPreset {
    uint32_t argb;
    float width;
    float opacity;
    bool highlighter;
    const wchar_t* label;
};

inline constexpr PenPreset kPresets[4] = {
    { 0xFF1E1E2Eu, 3.6f, 1.00f, false, L"黑笔" },
    { 0xFF7954D8u, 3.8f, 1.00f, false, L"紫笔" },
    { 0xFFE53935u, 3.8f, 1.00f, false, L"红笔" },
    { 0xFFFFD54Fu, 26.0f, 0.38f, true, L"荧光" },
};

inline D2D1_COLOR_F ArgbToD2D(uint32_t argb, float opacityOverride = -1.0f) {
    float a = opacityOverride >= 0.0f ? opacityOverride : ((argb >> 24) & 0xFF) / 255.0f;
    float r = ((argb >> 16) & 0xFF) / 255.0f;
    float g = ((argb >> 8) & 0xFF) / 255.0f;
    float b = (argb & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, a);
}

struct BoardImage {
    UINT w=0,h=0;
    std::vector<unsigned char> pixels; // immutable premultiplied BGRA
};
constexpr size_t kImageBudget=192ull*1024*1024;
struct Stroke {
    uint32_t argb = 0xFF1E1E2Eu;
    float baseWidth = 3.6f;
    float opacity = 1.0f;
    bool highlighter = false;
    bool isSharpPoly = false; // snapped straight line / triangle / rect
    bool teacher=false, dashed=false, chalk=false;
    uint64_t agentStep=0;
    uint64_t agentRun=0; // ephemeral ownership, never grants access across restarts
    std::shared_ptr<const BoardImage> image;
    ComPtr<ID2D1Bitmap1> imageGpu;
    bool Extended() const {return teacher || dashed || chalk || image;}
    std::vector<InkSample> samples;

    // Runtime cached GPU resources & bounds (rebuilt on demand)
    D2D1_RECT_F bounds = D2D1::RectF(0, 0, 0, 0);
    ComPtr<ID2D1Ink> d2dInk;
    ComPtr<ID2D1PathGeometry> d2dPoly;

    void UpdateBounds();

    void InvalidateGpu() {
        imageGpu.Reset();
        d2dInk.Reset();
        d2dPoly.Reset();
    }
};

struct Gap { float y, height; }; // y is measured on the original page
struct PdfPageItem {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    int pageIndex = 0;
    ComPtr<ID2D1Bitmap1> bitmap;
    std::vector<Gap> gaps;
    float sourceHeight=0; // Independent of the rounded display height after an insertion.
    double GapHeight() const { double sum=0;for(auto g:gaps)sum+=g.height;return sum; }
    float OriginalHeight() const { return sourceHeight>0?sourceHeight:float(double(h)-GapHeight()); }
    bool NeedsSourceHeight() const {
        return sourceHeight>0 && sourceHeight!=float(double(h)-GapHeight());
    }
};

struct UndoEntry {
    enum class Type {
        AddStroke,
        DeleteStrokes,
        MoveStrokes,
        RecolorStrokes,
        ClearAll, Replace,
    } type = Type::AddStroke;

    uint64_t agentRun=0;
    // For AddStroke: index of stroke
    // For DeleteStrokes / ClearAll: saved (index, Stroke) pairs
    // For MoveStrokes: indices + dx, dy
    // For RecolorStrokes: indices + oldColors + newColor
    std::vector<size_t> indices;
    std::vector<Stroke> savedStrokes;
    std::vector<uint32_t> oldColors;
    std::vector<size_t> removeOnSwap;
    std::vector<PdfPageItem> pages,layout;
    bool swapPages=false;
    uint32_t newColor = 0;
    float dx = 0.0f;
    float dy = 0.0f;
};

// Each stack owns at most 64 MiB of saved geometry, except when the newest
// operation alone is larger. Keep the last action reversible even after Clear.
class History {
    struct Item { UndoEntry entry; size_t bytes; };
    std::deque<Item> items;
    size_t bytes = 0;
public:
    bool empty() const { return items.empty(); }
    bool HasLayout() const {
        return std::any_of(items.begin(),items.end(),[](const Item& i){return i.entry.swapPages;});
    }
    size_t size() const { return items.size(); }
    UndoEntry& back() { return items.back().entry; }
    void clear() { items.clear(); bytes=0; }
    void pop_back() { bytes-=items.back().bytes; items.pop_back(); }
    void push_back(UndoEntry&& entry) {
        size_t n = sizeof(Item) + entry.removeOnSwap.capacity()*sizeof(size_t)
            +(entry.pages.capacity()+entry.layout.capacity())*sizeof(PdfPageItem) + entry.indices.capacity()*sizeof(size_t) +
            entry.oldColors.capacity()*sizeof(uint32_t) + entry.savedStrokes.capacity()*sizeof(Stroke);
        for (auto& stroke : entry.savedStrokes) {
            stroke.InvalidateGpu();
            if(stroke.image) n+=stroke.image->pixels.size();
            n += stroke.samples.capacity()*sizeof(InkSample);
        }
        items.push_back({std::move(entry),n});
        bytes+=n;
        while (items.size()>1 && (bytes>64ull*1024*1024 || items.size()>4096)) {
            bytes-=items.front().bytes;
            items.pop_front();
        }
    }
};

struct PdfSource;

// Bounds, capacity and immutable serialized bytes for each contiguous stroke block.
// Neither GPU handles nor mutable stroke pointers are sent to worker threads.
struct StrokeIndex {
    static constexpr size_t stride = 256;
    struct Block {
        D2D1_RECT_F box{};
        size_t points=0, imageBytes=0, extended=0;
        std::shared_ptr<const std::string> bytes;
    };
    std::vector<Block> blocks;
    size_t count=0, points=0, imageBytes=0, extended=0;
    void Invalidate() { blocks.clear(); count=points=imageBytes=extended=0; }
    void InvalidateFrom(size_t first) {
        // Keep blocks strictly before the first changed position.
        size_t keep = first/stride;
        while (blocks.size()>keep) {
            imageBytes-=blocks.back().imageBytes;
            extended-=blocks.back().extended;
            points -= blocks.back().points;
            blocks.pop_back();
        }
        count = std::min(count,keep*stride);
    }
    void Sync(const std::vector<Stroke>& strokes) {
        if (strokes.size() < count) Invalidate();
        for (; count<strokes.size(); ++count) {
            auto& s = strokes[count];
            auto b = s.bounds;
            if (count%stride==0) blocks.push_back({b});
            auto& block = blocks.back();
            block.box.left = std::min(block.box.left,b.left);
            block.box.top = std::min(block.box.top,b.top);
            block.box.right = std::max(block.box.right,b.right);
            block.box.bottom = std::max(block.box.bottom,b.bottom);
            if(s.Extended()) { ++block.extended; ++extended; }
            if(s.image) { block.imageBytes+=s.image->pixels.size(); imageBytes+=s.image->pixels.size(); }
            block.points += s.samples.size();
            block.bytes.reset();
            points += s.samples.size();
        }
    }
};

struct Document {
    float camX = 0.0f;
    float camY = 0.0f;
    float camZ = 1.0f;
    PaperKind paper = PaperKind::Grid;
    std::vector<Stroke> strokes;
    StrokeIndex index;
    std::vector<PdfPageItem> pdfPages,layout;
    std::wstring pdfPath;
    std::shared_ptr<PdfSource> pdfSource;
    History undoStack;
    History redoStack;
    bool dirty = false;

    // Visit in stacking order, skipping whole blocks outside the query. The optional
    // second viewport is for selected strokes dragged in from outside the screen.
    template<class Visit>
    void Query(D2D1_RECT_F area,Visit visit,bool extendedOnly=false,const D2D1_RECT_F* second=nullptr) {
        index.Sync(strokes);
        auto hits=[](D2D1_RECT_F a,D2D1_RECT_F b) {
            return a.left<=b.right && b.left<=a.right && a.top<=b.bottom && b.top<=a.bottom;
        };
        for(size_t n=0;n<index.blocks.size();++n) {
            auto& b=index.blocks[n];
            if((extendedOnly && !b.extended) || !(hits(b.box,area) || (second && hits(b.box,*second))))continue;
            size_t end=std::min(strokes.size(),(n+1)*StrokeIndex::stride);
            for(size_t i=n*StrokeIndex::stride;i<end;++i) {
                auto box=strokes[i].bounds;
                bool original=hits(box,area),moved=second && hits(box,*second);
                if(original || moved)visit(i,strokes[i],original,moved);
            }
        }
    }
};

} // namespace ink
