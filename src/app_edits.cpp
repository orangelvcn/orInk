#include "ink_app.h"
#include "board_io.h"

namespace ink {

std::wstring InkApp::CheckEdit(const std::vector<size_t>& remove,const std::vector<Stroke>& add){
    auto& d=m_doc;d.index.Sync(d.strokes);
    size_t pts=d.index.points,images=d.index.imageBytes;
    for(auto i:remove){
        if(i>=d.strokes.size())return L"笔迹不存在";
        auto& a=d.strokes[i];pts-=a.samples.size();
        if(a.image)images-=a.image->pixels.size();
    }
    for(auto& a:add){
        pts+=a.samples.size();if(a.image)images+=a.image->pixels.size();
        if(a.samples.empty() || a.samples.size()>kMaxPoints || !(a.baseWidth>0 && a.baseWidth<=10000) ||
            !std::all_of(a.samples.begin(),a.samples.end(),[](InkSample p){return std::abs(p.x)<=1e9f && std::abs(p.y)<=1e9f && p.r>0 && p.r<=10000;}))
            return L"超出笔迹范围，已取消";
    }
    if(pts>kTotalPoints || images>kImageBudget || d.strokes.size()-remove.size()+add.size()>kMaxStrokes)
        return L"板书容量不足，操作已取消";
    return {};
}
bool InkApp::Edit(std::vector<size_t> remove,std::vector<Stroke> add,std::vector<size_t> where,
          std::optional<std::vector<PdfPageItem>> pages,bool select) {
    auto& d=m_doc;
    if(remove.empty() && add.empty() && !pages)return false;
    if(auto error=CheckEdit(remove,add);!error.empty()){ShowToast(error);return false;}
    if(where.empty())for(size_t i=0;i<add.size();++i)where.push_back(d.strokes.size()-remove.size()+i);
    if(where.size()!=add.size())return false;
    for(auto& a:add){a.UpdateBounds();a.InvalidateGpu();}
    UndoEntry e;e.type=UndoEntry::Type::Replace;
    e.removeOnSwap=std::move(remove);e.indices=std::move(where);e.savedStrokes=std::move(add);
    if(pages) {
        e.swapPages=true;e.pages=std::move(*pages);e.layout=e.pages;
        for(auto& pg:e.layout) pg.bitmap.Reset();
    }
    ClearSelection();SwapEdit(d,e);
    if(e.swapPages) LayoutChanged();
    if(select) {
        m_selected.insert(e.removeOnSwap.begin(),e.removeOnSwap.end());
        UpdateSelectionBounds();m_tool=ToolKind::Lasso;lesson.mode=Mode::Write;
    }
    d.undoStack.push_back(std::move(e));d.redoStack.clear();
    m_renderer.MarkDryDirty();ScheduleAutoSave();RequestRender();return true;
}

void InkApp::LayoutChanged() {
    m_alignedPage=SIZE_MAX;lesson.thumbStart=-1;lesson.thumbs.clear();
    lesson.covers.clear();lesson.beams.clear();
    if(lesson.student)lesson.frozen=true;
}

void InkApp::AddGroup(std::vector<Stroke> group,bool select) {
    for(auto& stroke:group)stroke.teacher=lesson.privateInk;
    Edit({},std::move(group),{},{},select);
}

void InkApp::AddLineGroup(Stroke a) {
    std::vector<Stroke> v;
    a.dashed=lesson.dash;
    auto p=Pos(a.samples.front()),q=Pos(a.samples.back());
    auto w=a.baseWidth;auto c=a.argb;
    v.push_back(std::move(a));
    if(lesson.arrows>=1)Arrow(v,p,q,w,c);
    if(lesson.arrows>=2)Arrow(v,q,p,w,c);
    for(size_t i=1;i<v.size();++i) {
        v[i].opacity=v.front().opacity;
        v[i].highlighter=v.front().highlighter;
        v[i].chalk=v.front().chalk;
    }
    AddGroup(std::move(v));
}

void InkApp::ChangeSelection(float factor,float angle,bool toggle) {
    if(m_selected.empty()){ShowToast(L"请先套索选择笔迹或图片");return;}
    auto o=Center(m_selectionBounds);
    std::vector<size_t> ids(m_selected.begin(),m_selected.end());
    std::sort(ids.begin(),ids.end());
    std::vector<Stroke> out;
    bool changed=false;
    for(auto id:ids) {
        auto s=m_doc.strokes[id];
        if(toggle) {
            if(!s.image && s.samples.size()>1){s.dashed=!s.dashed;changed=true;}
        } else if(!Transform(s,o,o,factor,angle)){ShowToast(L"缩放超出范围");return;}
        out.push_back(std::move(s));
    }
    if(!toggle || changed)Edit(ids,std::move(out),ids,{},true);
}

void InkApp::InsertPlot() {
    auto bytes=m_ai.TakePlot();
    if(bytes.empty())return;
    if(HasGesture()){ShowToast(L"请先结束当前手势，再重试插图");m_ai.InsertResult(false);return;}
    auto im=DecodePng(bytes);
    if(!im || im->w!=1280 || im->h>2200){m_ai.InsertResult(false);ShowToast(L"无法读取绘图");return;}
    m_ai.InsertResult(InsertBoardImage(std::move(im)));
}
bool InkApp::InsertBoardImage(std::shared_ptr<const BoardImage> im) {
    float W=float(m_renderer.Width()),H=float(m_renderer.Height());
    float top=m_focusMode?0:m_renderer.ToolbarBottom();
    float k=std::min({.64f*W/im->w,.68f*std::max(1.f,H-top)/im->h,.5f*m_renderer.DpiScale()});
    auto p=ScreenToWorld((W-k*im->w)*.5f,(H+top-k*im->h)*.5f);
    float x=p.x+k*im->w/m_doc.camZ,y=p.y+k*im->h/m_doc.camZ;
    Stroke a;a.image=im;a.isSharpPoly=true;
    a.samples={{p.x,p.y,1},{x,p.y,1},{x,y,1},{p.x,y,1}};
    a.teacher=lesson.privateInk;
    return Edit({},{std::move(a)},{},{},true);
}

void InkApp::Paste(bool imageOnly) {
    Document clip;
    if(!ReadClip(m_hwnd,clip,imageOnly)) {ShowToast(L"剪贴板中没有可用图片或笔迹");return;}
    D2D1_RECT_F b;
    if(!ComputeDocumentBounds(clip,b))return;
    auto target=ScreenToWorld(float(m_renderer.Width())*.5f,float(m_renderer.Height())*.5f);
    if(m_hoverVisible && m_hoverX>0 && m_hoverY>m_renderer.ToolbarBottom() &&
        m_hoverX<m_renderer.Width() && m_hoverY<m_renderer.Height()) target=ScreenToWorld(m_hoverX,m_hoverY);
    auto k=std::min({1.f,m_renderer.Width()*.72f/(b.right-b.left)/m_doc.camZ,
                          m_renderer.Height()*.72f/(b.bottom-b.top)/m_doc.camZ});
    for(auto& a:clip.strokes)if(!Transform(a,Center(b),target,k,0))return;
    AddGroup(std::move(clip.strokes),true);
}

void InkApp::SliceInk() {
    auto& path=lesson.sweep;if(path.empty())return;
    float r=m_eraserWidth*.5f*m_renderer.DpiScale()/m_doc.camZ;
    auto area=LassoBounds(path);
    std::vector<size_t> ids,where;std::vector<Stroke> add;
    area.left-=r;area.top-=r;area.right+=r;area.bottom+=r;
    CutSweep sweep(path,r);
    m_doc.Query(area,[&](size_t i,Stroke& a,bool,bool) {
        if(a.image || a.teacher!=lesson.privateInk)return;
        auto pieces=sweep.Cut(a);
        if(!pieces)return;
        for(auto& s:*pieces){where.push_back(i-ids.size()+add.size());add.push_back(std::move(s));}
        ids.push_back(i);
    });
    Edit(std::move(ids),std::move(add),std::move(where));
}

void InkApp::SpaceAt(float y,float height,bool blank,bool publicOnly) {
    if(!m_doc.pdfPath.empty() && m_doc.pdfPages.empty()){ShowToast(L"请先关联原 PDF");return;}
    auto pg=m_doc.pdfPages;
    bool changedPages=blank;
    if(blank) {
        if(pg.empty()){ShowToast(L"请先导入 PDF");return;}
        size_t i=CurrentPage();
        auto ref=pg[i];y=ref.y+ref.h;
        float h=ref.OriginalHeight();height=h+44;
        pg.insert(pg.begin()+i+1,PdfPageItem{ref.x,y+44,ref.w,h,-1,{},{}});
        for(size_t j=i+2;j<pg.size();++j)pg[j].y+=height;
    } else {
        if(height<=0)return;
        for(auto& page:pg) {
            if(page.y>=y){page.y+=height;changedPages=true;}
            else if(page.y+page.h>y) {
                page.sourceHeight=page.OriginalHeight();
                double orig=double(y)-page.y;
                auto it=page.gaps.begin();
                while(it!=page.gaps.end() && orig>=double(it->y)+it->height){orig-=it->height;++it;}
                if(it!=page.gaps.end() && orig>=it->y) it->height+=height;
                else page.gaps.insert(it,{std::min(page.sourceHeight,float(orig)),height});
                page.h=float(page.sourceHeight+page.GapHeight());changedPages=true;
            }
        }
    }
    size_t gaps=0; float bottom=-1e9f;
    for(auto& p:pg) {
        if(pg.size()>100000 || p.h>1e8f || p.y>1e9f || p.y<bottom || p.OriginalHeight()<=0 ||
           (gaps+=p.gaps.size())>100000){ShowToast(L"页面布局超出范围");return;}
        bottom=p.y+p.h;
    }
    std::vector<size_t> ids;std::vector<Stroke> moved;
    for(size_t i=0;i<m_doc.strokes.size();++i) {
        auto& s=m_doc.strokes[i];
        if((publicOnly && s.teacher) || Center(s.bounds).y<y)continue;
        auto a=s;for(auto& p:a.samples)p.y+=height;
        ids.push_back(i);moved.push_back(std::move(a));
    }
    std::optional<std::vector<PdfPageItem>> layout;
    if(!changedPages && ids.empty()){ShowToast(L"下方没有内容，无需插空");return;}
    if(changedPages)layout=std::move(pg);
    bool ok=Edit(ids,std::move(moved),ids,std::move(layout));
    if(ok) {
        if(blank)JumpPdfPage(1);
        ShowToast(lesson.frozen?L"已插入空白，学生画面已冻结":L"已插入空白，可撤销");
    }
}

} // namespace ink
