#pragma once
#include "ink_types.h"
#include <optional>

namespace ink {

struct ShapeResult {
    std::wstring label;
    bool isSharpPoly = false;
    std::vector<InkSample> samples;
};

// Pressure & velocity -> radius mapping (OneNote-inspired concave curve)
float ComputeRadius(float baseWidth, bool isPen, float rawPressure, float prevRadius, float screenDist, float dtMs, bool pressureEnabled);

// Build GPU-native ID2D1Ink (Catmull-Rom -> Cubic Bezier) or ID2D1PathGeometry for sharp polygons
void BuildStrokeGpu(ID2D1Factory3* factory, ID2D1DeviceContext2* dc, Stroke& s);

// Incrementally append latest sample to active stroke's ID2D1Ink (O(1) live wet ink!)
void AppendActiveSampleGpu(ID2D1DeviceContext2* dc, Stroke& s);

// Zero-shrinkage Taubin corner-preserving smoothing + subtle entry/exit taper
void FinalizeStrokeGeometry(Stroke& s, float camZ, bool applyPressureTaper);

// Draw-and-Hold geometry recognition (Line, Circle, Ellipse, Triangle, Rectangle/Quad)
std::optional<ShapeResult> RecognizeShape(const std::vector<InkSample>& samples, float baseWidth, float camZ);

// Owns exactly one gesture. Geometry can be tested without a window or a GPU.
class StrokeInput {
public:
    enum class Change { None, Append, Rebuild };

    StrokeInput(PenPreset brush, bool stylus, bool pressureEnabled, float displayScale,
                Pt start, float pressure, double timeMs);
    Change Add(Pt point, float pressure, double timeMs, bool final = false);
    size_t RawSampleCount() const { return m_raw.samples.size(); }
    std::wstring Snap(size_t limit = SIZE_MAX);
    Stroke Finish() &&;

    Stroke& Preview() { return m_shape ? *m_shape : m_raw; }
    bool Snapped() const { return m_shape.has_value(); }
    bool AimingLine() const { return m_shape && m_shape->isSharpPoly && m_shape->samples.size() == 2; }

private:
    Stroke m_raw;
    std::optional<Stroke> m_shape;
    Pt m_end;
    bool m_stylus;
    bool m_dynamic;
    float m_scale;
    double m_lastTime;
};

// Delete/restore sorted selections or a sequence of eraser sweeps.
void RemoveIndexedStrokes(std::vector<Stroke>& strokes, UndoEntry& e);
void RestoreIndexedStrokes(std::vector<Stroke>& strokes, UndoEntry& e);

// Hit test stroke eraser against a stroke in world coordinates
// One spatial index per gesture. An empty optional means there was no cut.
class CutSweep {
    struct Node {D2D1_RECT_F box{}; size_t first=0,end=0,left=0,right=0;};
    const std::vector<Pt>& path;
    float radius;
    std::vector<Node> nodes;
    size_t Build(size_t first,size_t end);
    void Query(size_t node,D2D1_RECT_F box,std::vector<size_t>& candidates)const;
public:
    CutSweep(const std::vector<Pt>& points,float r);
    std::optional<std::vector<Stroke>> Cut(const Stroke& stroke)const;
};
bool HitTestSweep(const Stroke& s, Pt from, Pt to, float hitRadius);

// Point-in-polygon for lasso selection
bool PointInPolygon(float x, float y, const std::vector<Pt>& poly);

// Select at least half the path by length. Share the polygon bounds across all candidates.
D2D1_RECT_F LassoBounds(const std::vector<Pt>& poly);
bool StrokeInLasso(const Stroke& s, const std::vector<Pt>& poly, const D2D1_RECT_F& bounds);
bool StrokeInLasso(const Stroke& s, const std::vector<Pt>& poly);

// Compute bounding box of all strokes and PDF pages
bool ComputeDocumentBounds(const Document& doc, D2D1_RECT_F& outRect, bool includeTeacher=true);

} // namespace ink
