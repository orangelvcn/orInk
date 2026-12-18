#include "ink_engine.h"
#include <cmath>

namespace ink {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float DistPtSeg(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    if (l2 <= 1e-8f) return std::hypot(px - ax, py - ay);
    float t = std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0f, 1.0f);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

std::vector<Pt> Resample(const std::vector<Pt>& pts, int N) {
    if (pts.size() < 2) return pts;
    float total = 0.0f;
    for (size_t i = 1; i < pts.size(); ++i)
        total += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    if (total <= 1e-4f) return { pts[0] };

    float step = total / float(N - 1);
    std::vector<Pt> out;
    out.reserve(N);
    out.push_back(pts[0]);

    float acc = 0.0f;
    Pt prev = pts[0];
    for (size_t i = 1; i < pts.size(); ++i) {
        Pt cur = pts[i];
        float d = std::hypot(cur.x - prev.x, cur.y - prev.y);
        while (acc + d >= step && int(out.size()) < N && d > 1e-5f) {
            float t = (step - acc) / d;
            Pt np{ prev.x + t * (cur.x - prev.x), prev.y + t * (cur.y - prev.y) };
            out.push_back(np);
            prev = np;
            d = std::hypot(cur.x - prev.x, cur.y - prev.y);
            acc = 0.0f;
        }
        acc += d;
        prev = cur;
    }
    while (int(out.size()) < N) out.push_back(pts.back());
    return out;
}

void RdpRec(const std::vector<Pt>& pts, size_t a, size_t b, float eps, std::vector<uint8_t>& keep) {
    if (b <= a + 1) return;
    float maxD = 0.0f;
    size_t idx = a;
    for (size_t i = a + 1; i < b; ++i) {
        float d = DistPtSeg(pts[i].x, pts[i].y, pts[a].x, pts[a].y, pts[b].x, pts[b].y);
        if (d > maxD) {
            maxD = d;
            idx = i;
        }
    }
    if (maxD > eps) {
        keep[idx] = 1;
        RdpRec(pts, a, idx, eps, keep);
        RdpRec(pts, idx, b, eps, keep);
    }
}

std::vector<Pt> SimplifyClosed(const std::vector<Pt>& pts, float eps, float diag) {
    if (pts.size() < 3) return pts;
    std::vector<uint8_t> keep(pts.size(), 0);
    keep.front() = keep.back() = 1;
    RdpRec(pts, 0, pts.size() - 1, eps, keep);
    std::vector<Pt> v;
    for (size_t i = 0; i < pts.size(); ++i)
        if (keep[i]) v.push_back(pts[i]);
    if (v.size() > 1 && std::hypot(v.front().x - v.back().x, v.front().y - v.back().y) < std::max(eps, diag * 0.08f))
        v.pop_back();

    bool changed = true;
    while (changed && v.size() > 3) {
        changed = false;
        size_t n = v.size();
        for (size_t i = 0; i < n; ++i) {
            size_t j = (i + 1) % n;
            if (std::hypot(v[j].x - v[i].x, v[j].y - v[i].y) < diag * 0.13f) {
                v[i] = { (v[i].x + v[j].x) * 0.5f, (v[i].y + v[j].y) * 0.5f };
                v.erase(v.begin() + ptrdiff_t(j));
                changed = true;
                break;
            }
        }
        if (changed) continue;
        for (size_t i = 0; i < n; ++i) {
            Pt a = v[(i + n - 1) % n], b = v[i], c = v[(i + 1) % n];
            float dx1 = b.x - a.x, dy1 = b.y - a.y;
            float dx2 = c.x - b.x, dy2 = c.y - b.y;
            float l1 = std::hypot(dx1, dy1), l2 = std::hypot(dx2, dy2);
            if (l1 > 1e-4f && l2 > 1e-4f && (dx1 * dx2 + dy1 * dy2) / (l1 * l2) > 0.88f) {
                v.erase(v.begin() + ptrdiff_t(i));
                changed = true;
                break;
            }
        }
    }
    return v;
}

struct EllipseFit {
    float cx, cy, rx, ry, th, err;
};

EllipseFit FitEllipse(const std::vector<Pt>& u) {
    float cx = 0, cy = 0;
    for (auto& p : u) { cx += p.x; cy += p.y; }
    cx /= float(u.size()); cy /= float(u.size());
    float cxx = 0, cyy = 0, cxy = 0;
    for (auto& p : u) {
        float dx = p.x - cx, dy = p.y - cy;
        cxx += dx * dx; cyy += dy * dy; cxy += dx * dy;
    }
    cxx /= float(u.size()); cyy /= float(u.size()); cxy /= float(u.size());
    float tr = cxx + cyy;
    float disc = std::hypot(cxx - cyy, 2.0f * cxy);
    float rx = std::sqrt(std::max(1e-5f, tr + disc));
    float ry = std::sqrt(std::max(1e-5f, tr - disc));
    float th = 0.5f * std::atan2(2.0f * cxy, cxx - cyy);
    float cs = std::cos(th), sn = std::sin(th);
    float err = 0.0f;
    for (auto& p : u) {
        float dx = p.x - cx, dy = p.y - cy;
        err += std::abs(std::hypot((dx * cs + dy * sn) / rx, (-dx * sn + dy * cs) / ry) - 1.0f);
    }
    return { cx, cy, rx, ry, th, err / float(u.size()) };
}

float PolyError(const std::vector<Pt>& u, const std::vector<Pt>& verts) {
    float err = 0.0f;
    size_t m = verts.size();
    for (auto& p : u) {
        float md = 1e30f;
        for (size_t j = 0; j < m; ++j) {
            const Pt& a = verts[j];
            const Pt& b = verts[(j + 1) % m];
            md = std::min(md, DistPtSeg(p.x, p.y, a.x, a.y, b.x, b.y));
        }
        err += md;
    }
    return err / float(u.size());
}

std::vector<InkSample> MakeRectSamples(const std::vector<Pt>& verts, const std::vector<Pt>& u, float radius) {
    float bestL = 0.0f, ang = 0.0f;
    for (size_t i = 0; i < verts.size(); ++i) {
        Pt a = verts[i], b = verts[(i + 1) % verts.size()];
        float l = std::hypot(b.x - a.x, b.y - a.y);
        if (l > bestL) { bestL = l; ang = std::atan2(b.y - a.y, b.x - a.x); }
    }
    float mod = std::fmod(std::fmod(ang, kPi * 0.5f) + kPi * 0.5f, kPi * 0.5f);
    if (mod < 0.14f || mod > kPi * 0.5f - 0.14f) ang = 0.0f;
    float cs = std::cos(-ang), sn = std::sin(-ang);
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (auto& p : u) {
        float rx = p.x * cs - p.y * sn;
        float ry = p.x * sn + p.y * cs;
        if (rx < x0) x0 = rx; if (ry < y0) y0 = ry;
        if (rx > x1) x1 = rx; if (ry > y1) y1 = ry;
    }
    float c2 = std::cos(ang), s2 = std::sin(ang);
    auto rot = [&](float x, float y) -> InkSample {
        return { x * c2 - y * s2, x * s2 + y * c2, radius };
    };
    return { rot(x0, y0), rot(x1, y0), rot(x1, y1), rot(x0, y1), rot(x0, y0) };
}

std::vector<InkSample> MakeEllipseSamples(float cx, float cy, float rx, float ry, float th, float radius, int steps = 72) {
    if (std::abs(std::sin(th)) < 0.14f) th = 0.0f;
    else if (std::abs(std::cos(th)) < 0.14f) th = kPi * 0.5f;
    float cs = std::cos(th), sn = std::sin(th);
    std::vector<InkSample> out;
    out.reserve(steps + 1);
    for (int i = 0; i <= steps; ++i) {
        float t = float(i) / float(steps) * kPi * 2.0f;
        float lx = rx * std::cos(t), ly = ry * std::sin(t);
        out.push_back({ cx + lx * cs - ly * sn, cy + lx * sn + ly * cs, radius });
    }
    return out;
}

D2D1_INK_BEZIER_SEGMENT MakeCatmullSegment(const InkSample& p0, const InkSample& p1, const InkSample& p2, const InkSample& p3) {
    // Match tangents on both sides of each sample. Short adjacent segments
    // limit the handle length so a fast stroke cannot loop back on pen-up.
    auto handle = [](const InkSample& a, const InkSample& b, const InkSample& c) {
        float ux = b.x - a.x, uy = b.y - a.y;
        float vx = c.x - b.x, vy = c.y - b.y;
        float u = std::hypot(ux, uy), v = std::hypot(vx, vy);
        if (u < 1e-5f || v < 1e-5f) return Pt{};
        ux /= u; uy /= u; vx /= v; vy /= v;
        float turn = std::clamp((ux * vx + uy * vy - 0.10f) / 0.70f, 0.0f, 1.0f);
        float k = std::min(u, v) * turn / 6.0f;
        return Pt{ (ux + vx) * k, (uy + vy) * k };
    };
    Pt start = handle(p0, p1, p2);
    Pt end = handle(p1, p2, p3);
    float c1x = p1.x + start.x, c1y = p1.y + start.y;
    float c2x = p2.x - end.x, c2y = p2.y - end.y;
    float low = std::max(0.35f, std::min(p1.r, p2.r));
    float high = std::max(low, std::max(p1.r, p2.r));
    float c1r = std::clamp(p1.r + (p2.r - p0.r) / 6.0f, low, high);
    float c2r = std::clamp(p2.r - (p3.r - p1.r) / 6.0f, low, high);

    return D2D1::InkBezierSegment(
        D2D1::InkPoint({ c1x, c1y }, c1r),
        D2D1::InkPoint({ c2x, c2y }, c2r),
        D2D1::InkPoint({ p2.x, p2.y }, std::max(0.35f, p2.r))
    );
}

} // namespace

float ComputeRadius(float baseWidth, bool isPen, float rawPressure, float prevRadius, float screenDist, float dtMs, bool pressureEnabled) {
    float half = std::max(0.5f, baseWidth * 0.5f);
    if (!pressureEnabled) return half;

    float v = screenDist / std::max(3.0f, dtMs);
    float vf = 1.0f - 0.22f * std::clamp((v - 0.35f) / 1.9f, 0.0f, 1.0f);

    float targetMult = 1.0f;
    if (isPen) {
        if (rawPressure <= 0.0f) {
            return prevRadius > 0.0f ? prevRadius : half * 0.42f;
        }
        float p = std::clamp(rawPressure, 0.0f, 1.0f);
        targetMult = (0.26f + 1.16f * std::pow(p, 1.30f)) * vf;
    } else {
        if (prevRadius <= 0.0f) return half * 0.88f;
        targetMult = std::max(0.32f, 1.14f - 0.54f * std::clamp((v - 0.12f) / 1.8f, 0.0f, 1.0f));
    }

    float targetR = std::max(0.35f, half * targetMult);
    if (prevRadius <= 0.0f) return targetR;
    return isPen ? (prevRadius * 0.35f + targetR * 0.65f) : (prevRadius * 0.65f + targetR * 0.35f);
}

void BuildStrokeGpu(ID2D1Factory3* factory, ID2D1DeviceContext2* dc, Stroke& s) {
    s.InvalidateGpu();
    s.UpdateBounds();
    if (s.samples.empty()) return;

    if ((s.isSharpPoly || s.dashed) && factory) {
        ComPtr<ID2D1PathGeometry> geo;
        if (SUCCEEDED(factory->CreatePathGeometry(&geo))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(s.samples[0].x, s.samples[0].y), D2D1_FIGURE_BEGIN_HOLLOW);
                for (size_t i = 1; i < s.samples.size(); ++i)
                    sink->AddLine(D2D1::Point2F(s.samples[i].x, s.samples[i].y));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                s.d2dPoly = geo;
            }
        }
        return;
    }

    if (!dc) return;
    D2D1_INK_POINT start = D2D1::InkPoint({ s.samples[0].x, s.samples[0].y }, std::max(0.35f, s.samples[0].r));
    ComPtr<ID2D1Ink> inkObj;
    if (FAILED(dc->CreateInk(&start, &inkObj))) return;

    const size_t n = s.samples.size();
    if (n == 1) {
        D2D1_INK_BEZIER_SEGMENT dot = D2D1::InkBezierSegment(
            start,
            start,
            D2D1::InkPoint({ start.x + 0.01f, start.y }, start.radius)
        );
        inkObj->AddSegments(&dot, 1);
    } else {
        std::vector<D2D1_INK_BEZIER_SEGMENT> segs;
        segs.reserve(n - 1);
        for (size_t i = 0; i + 1 < n; ++i) {
            const InkSample& p0 = s.samples[i > 0 ? i - 1 : 0];
            const InkSample& p1 = s.samples[i];
            const InkSample& p2 = s.samples[i + 1];
            const InkSample& p3 = s.samples[i + 2 < n ? i + 2 : n - 1];
            segs.push_back(MakeCatmullSegment(p0, p1, p2, p3));
        }
        inkObj->AddSegments(segs.data(), static_cast<UINT32>(segs.size()));
    }
    s.d2dInk = inkObj;
}

void AppendActiveSampleGpu(ID2D1DeviceContext2* dc, Stroke& s) {
    if (!dc || s.samples.empty()) return;
    const size_t n = s.samples.size();
    if (!s.d2dInk) {
        D2D1_INK_POINT start = D2D1::InkPoint({ s.samples[0].x, s.samples[0].y }, std::max(0.35f, s.samples[0].r));
        dc->CreateInk(&start, &s.d2dInk);
        if (s.d2dInk && n == 1) {
            D2D1_INK_BEZIER_SEGMENT dot = D2D1::InkBezierSegment(
                start, start, D2D1::InkPoint({ start.x + 0.01f, start.y }, start.radius)
            );
            s.d2dInk->AddSegments(&dot, 1);
        }
        return;
    }

    if (n < 2) return;
    UINT32 segCount = s.d2dInk->GetSegmentCount();
    // If initial dot placeholder was present for n==2, replace it cleanly
    if (n == 2 && segCount == 1) {
        D2D1_INK_BEZIER_SEGMENT seg = MakeCatmullSegment(s.samples[0], s.samples[0], s.samples[1], s.samples[1]);
        s.d2dInk->SetSegmentAtEnd(&seg);
        return;
    }

    // Refine the previous segment's outgoing tangent now that s.samples[n-1] is known
    if (n >= 3 && segCount >= 1) {
        size_t prev = n - 3;
        const InkSample& p0 = s.samples[prev > 0 ? prev - 1 : 0];
        const InkSample& p1 = s.samples[prev];
        const InkSample& p2 = s.samples[prev + 1];
        const InkSample& p3 = s.samples[prev + 2];
        D2D1_INK_BEZIER_SEGMENT prevSeg = MakeCatmullSegment(p0, p1, p2, p3);
        s.d2dInk->SetSegmentAtEnd(&prevSeg);
    }

    // Append the new tail segment (O(1)!)
    size_t i = n - 2;
    const InkSample& p0 = s.samples[i > 0 ? i - 1 : 0];
    const InkSample& p1 = s.samples[i];
    const InkSample& p2 = s.samples[i + 1];
    D2D1_INK_BEZIER_SEGMENT seg = MakeCatmullSegment(p0, p1, p2, p2);
    s.d2dInk->AddSegments(&seg, 1);
}

void FinalizeStrokeGeometry(Stroke& s, float camZ, bool applyPressureTaper) {
    auto& pts = s.samples;
    const size_t n = pts.size();
    if (n < 4) {
        s.UpdateBounds();
        return;
    }

    float z = std::max(0.05f, camZ);
    float chord = 6.0f / z;
    float maxSpan = 24.0f / z;
    float maxShift = 2.0f / z;

    std::vector<uint8_t> lock(n, 0);
    lock.front() = lock.back() = 1;
    for (size_t i = 1; i + 1 < n; ++i) {
        if (std::hypot(pts[i + 1].x - pts[i - 1].x, pts[i + 1].y - pts[i - 1].y) > maxSpan) {
            lock[i] = 1;
            continue;
        }
        size_t j = i;
        float d1 = 0.0f;
        while (j > 0 && d1 < chord) {
            d1 += std::hypot(pts[j].x - pts[j - 1].x, pts[j].y - pts[j - 1].y);
            --j;
        }
        size_t k = i;
        float d2 = 0.0f;
        while (k + 1 < n && d2 < chord) {
            d2 += std::hypot(pts[k + 1].x - pts[k].x, pts[k + 1].y - pts[k].y);
            ++k;
        }
        float dx1 = pts[i].x - pts[j].x, dy1 = pts[i].y - pts[j].y;
        float dx2 = pts[k].x - pts[i].x, dy2 = pts[k].y - pts[i].y;
        float l1 = std::hypot(dx1, dy1), l2 = std::hypot(dx2, dy2);
        if (l1 * z > 0.5f && l2 * z > 0.5f && (dx1 * dx2 + dy1 * dy2) / (l1 * l2) <= 0.45f)
            lock[i] = 1;
    }

    std::vector<InkSample> orig = pts;
    std::vector<InkSample> cur(n);
    auto taubin = [&](float w) {
        cur = pts;
        for (size_t i = 1; i + 1 < n; ++i) {
            if (!lock[i]) {
                pts[i].x = cur[i].x + w * ((cur[i - 1].x + cur[i + 1].x) * 0.5f - cur[i].x);
                pts[i].y = cur[i].y + w * ((cur[i - 1].y + cur[i + 1].y) * 0.5f - cur[i].y);
            }
        }
    };
    for (int pass = 0; pass < 3; ++pass) {
        taubin(0.48f);
        taubin(-0.50f);
    }
    for (size_t i = 1; i + 1 < n; ++i) {
        float dx = pts[i].x - orig[i].x, dy = pts[i].y - orig[i].y;
        float d = std::hypot(dx, dy);
        if (d > maxShift) {
            float k = maxShift / d;
            pts[i].x = orig[i].x + dx * k;
            pts[i].y = orig[i].y + dy * k;
        }
    }

    if (applyPressureTaper) {
        for (int pass = 0; pass < 2; ++pass) {
            cur = pts;
            for (size_t i = 1; i + 1 < n; ++i) {
                if (!lock[i]) pts[i].r = 0.25f * cur[i - 1].r + 0.5f * cur[i].r + 0.25f * cur[i + 1].r;
            }
        }
        float totalLen = 0.0f;
        for (size_t i = 1; i < n; ++i)
            totalLen += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
        if (totalLen * z > 14.0f) {
            pts[0].r = std::max(0.35f, std::min(pts[0].r, pts[1].r * 0.72f));
            pts[n - 2].r = std::max(0.35f, pts[n - 2].r * 0.80f);
            pts[n - 1].r = std::max(0.35f, std::min(pts[n - 1].r * 0.50f, pts[n - 2].r * 0.65f));
        }
    }
    s.UpdateBounds();
}

std::optional<ShapeResult> RecognizeShape(const std::vector<InkSample>& samples, float baseWidth, float camZ) {
    if (samples.size() < 4) return std::nullopt;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, L = 0.0f;
    std::vector<Pt> pts;
    pts.reserve(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
        float x = samples[i].x, y = samples[i].y;
        pts.push_back({ x, y });
        if (x < x0) x0 = x; if (y < y0) y0 = y;
        if (x > x1) x1 = x; if (y > y1) y1 = y;
        if (i) L += std::hypot(x - samples[i - 1].x, y - samples[i - 1].y);
    }
    float diag = std::hypot(x1 - x0, y1 - y0);
    float dEnd = std::hypot(pts.back().x - pts.front().x, pts.back().y - pts.front().y);
    float z = std::max(0.05f, camZ);
    if (diag * z < 22.0f || L * z < 28.0f) return std::nullopt;

    float radius = std::max(0.6f, baseWidth * 0.5f);

    // 1. Straight line
    if (dEnd > diag * 0.72f && L / std::max(1e-4f, dEnd) < 1.16f) {
        float maxD = 0.0f;
        for (auto& p : pts)
            maxD = std::max(maxD, DistPtSeg(p.x, p.y, pts.front().x, pts.front().y, pts.back().x, pts.back().y));
        if (maxD / dEnd < 0.085f) {
            Pt a = pts.front(), b = pts.back();
            if (std::abs(b.y - a.y) < std::abs(b.x - a.x) * 0.07f) b.y = a.y;
            else if (std::abs(b.x - a.x) < std::abs(b.y - a.y) * 0.07f) b.x = a.x;
            return ShapeResult{ L"直线", true, { { a.x, a.y, radius }, { b.x, b.y, radius } } };
        }
    }

    // 2. Closed shapes (Triangle, Rectangle/Quad, Circle, Ellipse)
    if (dEnd < std::max(30.0f / z, diag * 0.36f)) {
        std::vector<Pt> loop = pts;
        loop.push_back(pts.front());
        auto u = Resample(loop, 64);
        auto el = FitEllipse(u);
        auto v = SimplifyClosed(loop, std::max(6.0f / z, diag * 0.045f), diag);

        if (v.size() == 3) {
            float pe = PolyError(u, v) / diag;
            if (pe < 0.065f && (pe < el.err * 0.85f || el.err > 0.11f)) {
                return ShapeResult{
                    L"三角形", true,
                    { { v[0].x, v[0].y, radius }, { v[1].x, v[1].y, radius }, { v[2].x, v[2].y, radius }, { v[0].x, v[0].y, radius } }
                };
            }
        }
        if (v.size() == 4) {
            float pe = PolyError(u, v) / diag;
            if (pe < 0.065f && (el.err > 0.115f || pe < el.err * 0.72f)) {
                bool isRect = true;
                for (size_t i = 0; i < 4; ++i) {
                    Pt a = v[(i + 3) % 4], b = v[i], c = v[(i + 1) % 4];
                    float dx1 = b.x - a.x, dy1 = b.y - a.y;
                    float dx2 = c.x - b.x, dy2 = c.y - b.y;
                    float l1 = std::hypot(dx1, dy1), l2 = std::hypot(dx2, dy2);
                    if (l1 < 1e-4f || l2 < 1e-4f || std::abs((dx1 * dx2 + dy1 * dy2) / (l1 * l2)) > 0.36f)
                        isRect = false;
                }
                if (isRect) return ShapeResult{ L"矩形", true, MakeRectSamples(v, u, radius) };
                return ShapeResult{
                    L"四边形", true,
                    { { v[0].x, v[0].y, radius }, { v[1].x, v[1].y, radius }, { v[2].x, v[2].y, radius }, { v[3].x, v[3].y, radius }, { v[0].x, v[0].y, radius } }
                };
            }
        }
        if (el.err < 0.155f && std::min(el.rx, el.ry) * z >= 8.0f) {
            if (std::min(el.rx, el.ry) / std::max(el.rx, el.ry) >= 0.82f) {
                float r = (el.rx + el.ry) * 0.5f;
                return ShapeResult{ L"正圆", false, MakeEllipseSamples(el.cx, el.cy, r, r, 0.0f, radius) };
            }
            return ShapeResult{ L"椭圆", false, MakeEllipseSamples(el.cx, el.cy, el.rx, el.ry, el.th, radius) };
        }
    }

    return std::nullopt;
}

StrokeInput::StrokeInput(PenPreset brush, bool stylus, bool pressureEnabled, float displayScale,
                         Pt start, float pressure, double timeMs)
    : m_end(start), m_stylus(stylus), m_dynamic(pressureEnabled && !brush.highlighter),
      m_scale(std::max(0.01f, displayScale)), m_lastTime(timeMs) {
    m_raw.argb = brush.argb;
    m_raw.baseWidth = brush.width;
    m_raw.opacity = brush.opacity;
    m_raw.highlighter = brush.highlighter;
    float radius = ComputeRadius(brush.width, stylus, pressure, 0, 0, 16, m_dynamic);
    m_raw.samples.push_back({ start.x, start.y, radius });
}

StrokeInput::Change StrokeInput::Add(Pt point, float pressure, double timeMs, bool final) {
    if (AimingLine()) {
        const auto& start = m_shape->samples.front();
        auto& end = m_shape->samples.back();
        if (std::abs(point.y - start.y) < std::abs(point.x - start.x) * 0.07f) point.y = start.y;
        else if (std::abs(point.x - start.x) < std::abs(point.y - start.y) * 0.07f) point.x = start.x;
        if (point.x == end.x && point.y == end.y) return Change::None;
        end.x = point.x;
        end.y = point.y;
        return Change::Rebuild;
    }
    if (m_shape) {
        if (std::hypot(point.x - m_end.x, point.y - m_end.y) * m_scale <= 10.0f)
            return Change::None;
        m_shape.reset();
    }

    // Keep the unfiltered tip even when a small movement is below the jitter threshold.
    m_end = point;
    if (final) return Change::None; // Finish attaches the tip once, without a redundant GPU update.
    auto& pts = m_raw.samples;
    auto& last = pts.back();
    float dx = point.x - last.x, dy = point.y - last.y;
    float distance = std::hypot(dx, dy) * m_scale;
    if (distance < (m_stylus ? 0.55f : 0.95f)) {
        if (m_dynamic && m_stylus && pts.size() == 1 && pressure > 0) {
            float r = ComputeRadius(m_raw.baseWidth, true, pressure, last.r, 0, 1, true);
            if (r > last.r) {
                last.r = r;
                return Change::Rebuild;
            }
        }
        return Change::None;
    }

    float dt = float(std::max(1.0, timeMs - m_lastTime));
    m_lastTime = timeMs;
    float k = distance >= 6 ? 1.0f : distance >= 3 ? 0.94f : m_stylus ? 0.82f : 0.72f;
    float r = ComputeRadius(m_raw.baseWidth, m_stylus, pressure, last.r, distance, dt, m_dynamic);
    pts.push_back({ last.x + dx * k, last.y + dy * k, r });
    return Change::Append;
}

std::wstring StrokeInput::Snap(size_t limit) {
    if (m_shape) return {};
    auto shape = RecognizeShape(m_raw.samples, m_raw.baseWidth, m_scale);
    if (!shape || shape->samples.size()>limit) return {};
    auto& preview = m_shape.emplace();
    preview.argb = m_raw.argb;
    preview.baseWidth = m_raw.baseWidth;
    preview.opacity = m_raw.opacity;
    preview.highlighter = m_raw.highlighter;
    preview.chalk = m_raw.chalk;
    preview.isSharpPoly = shape->isSharpPoly;
    preview.samples = std::move(shape->samples);
    return shape->label;
}

Stroke StrokeInput::Finish() && {
    if (m_shape) return std::move(*m_shape);
    const auto& last = m_raw.samples.back();
    if (std::hypot(m_end.x - last.x, m_end.y - last.y) * m_scale > 0.01f)
        m_raw.samples.push_back({ m_end.x, m_end.y, last.r });
    FinalizeStrokeGeometry(m_raw, m_scale, m_dynamic);
    m_raw.InvalidateGpu();
    return std::move(m_raw);
}

namespace {
D2D1_INK_BEZIER_SEGMENT Segment(const Stroke& s, size_t i) {
    const auto& p = s.samples;
    return MakeCatmullSegment(p[i ? i-1 : 0], p[i], p[i+1], p[std::min(i+2, p.size()-1)]);
}

InkSample Mid(const InkSample& a, const InkSample& b) {
    return { (a.x+b.x)*.5f, (a.y+b.y)*.5f, (a.r+b.r)*.5f };
}

// Split the exact Direct2D cubic, including its pressure channel.
template<class Visit>
bool Flatten(const InkSample& a, const InkSample& b, const InkSample& c, const InkSample& d,
             int depth, Visit& visit) {
    constexpr float tolerance = .08f;
    if (!depth || (DistPtSeg(b.x,b.y,a.x,a.y,d.x,d.y) <= tolerance &&
                   DistPtSeg(c.x,c.y,a.x,a.y,d.x,d.y) <= tolerance &&
                   std::abs(b.r-a.r) + std::abs(c.r-d.r) + std::abs(a.r-d.r) <= .35f))
        return visit(a,d);
    auto ab = Mid(a,b), bc = Mid(b,c), cd = Mid(c,d);
    auto left = Mid(ab,bc), right = Mid(bc,cd), mid = Mid(left,right);
    return Flatten(a,ab,left,mid,depth-1,visit) || Flatten(mid,right,cd,d,depth-1,visit);
}

template<class Visit>
bool WalkPath(const Stroke& s, Visit visit) {
    for (size_t i=0; i+1<s.samples.size(); ++i) {
        const auto& a = s.samples[i];
        const auto& d = s.samples[i+1];
        if (s.isSharpPoly || s.dashed) {
            if (visit({a.x,a.y,s.baseWidth/2},{d.x,d.y,s.baseWidth/2})) return true;
        } else {
            auto seg = Segment(s,i);
            auto b = seg.point1, c = seg.point2;
            if (Flatten(a,{b.x,b.y,b.radius},{c.x,c.y,c.radius},d,12,visit)) return true;
        }
    }
    return false;
}
}

void Stroke::UpdateBounds() {
    if (samples.empty()) { bounds = {}; return; }
    bounds = D2D1::RectF(samples[0].x,samples[0].y,samples[0].x,samples[0].y);
    float radius = baseWidth * .6f;
    auto expand = [&](float x,float y,float r) {
        bounds.left = std::min(bounds.left,x);
        bounds.top = std::min(bounds.top,y);
        bounds.right = std::max(bounds.right,x);
        bounds.bottom = std::max(bounds.bottom,y);
        radius = std::max(radius,r);
    };
    for (size_t i=0; i<samples.size(); ++i) {
        expand(samples[i].x,samples[i].y,samples[i].r);
        if (!image && !isSharpPoly && !dashed && i+1<samples.size()) {
            auto seg = Segment(*this,i);
            expand(seg.point1.x,seg.point1.y,seg.point1.radius);
            expand(seg.point2.x,seg.point2.y,seg.point2.radius);
        }
    }
    if(image)return;
    // Chalk offset <= 128*.009*r plus a .34*r grain radius on each axis.
    float pad = (chalk ? 1.5f : 1.f)*radius+2;
    bounds.left -= pad; bounds.top -= pad;
    bounds.right += pad; bounds.bottom += pad;
}

// Indices are in undo order. Each strictly ascending run can be restored
// in one backward pass. Between runs the indices refer to the new live vector.
void RestoreIndexedStrokes(std::vector<Stroke>& strokes, UndoEntry& e) {
    for (size_t first = 0; first < e.indices.size();) {
        size_t end = first + 1;
        while (end < e.indices.size() && e.indices[end-1] < e.indices[end]) ++end;
        size_t from = strokes.size();
        strokes.resize(from + end - first);
        size_t to = strokes.size();
        for (size_t i = end; i-- > first;) {
            while (to > e.indices[i] + 1) strokes[--to] = std::move(strokes[--from]);
            strokes[--to] = std::move(e.savedStrokes[i]);
        }
        first = end;
    }
}

void RemoveIndexedStrokes(std::vector<Stroke>& strokes, UndoEntry& e) {
    e.savedStrokes.resize(e.indices.size());
    for (size_t end = e.indices.size(); end;) {
        size_t first = end - 1;
        while (first && e.indices[first-1] < e.indices[first]) --first;
        size_t out = e.indices[first], next = first;
        for (size_t i = out; i < strokes.size(); ++i) {
            if (next < end && i == e.indices[next]) {
                strokes[i].InvalidateGpu();
                e.savedStrokes[next++] = std::move(strokes[i]);
            } else {
                strokes[out++] = std::move(strokes[i]);
            }
        }
        strokes.resize(out);
        end = first;
    }
}

bool HitTestSweep(const Stroke& s, Pt from, Pt to, float hitRadius) {
    if (s.samples.empty() ||
        std::max(from.x,to.x) < s.bounds.left-hitRadius || std::min(from.x,to.x) > s.bounds.right+hitRadius ||
        std::max(from.y,to.y) < s.bounds.top-hitRadius || std::min(from.y,to.y) > s.bounds.bottom+hitRadius)
        return false;

    auto nearSweep = [&](const InkSample& p) {
        return DistPtSeg(p.x,p.y,from.x,from.y,to.x,to.y) <= hitRadius+p.r;
    };
    if (nearSweep(s.samples.front())) return true;
    float dx = to.x-from.x, dy = to.y-from.y;
    return WalkPath(s,[&](const InkSample& a, const InkSample& b) {
        if (nearSweep(b)) return true;
        float bx = b.x-a.x, by = b.y-a.y;
        auto nearTip = [&](Pt p) {
            float l2 = bx*bx+by*by;
            if (!l2) return false;
            float t = std::clamp(((p.x-a.x)*bx+(p.y-a.y)*by)/l2,0.f,1.f);
            return std::hypot(p.x-a.x-t*bx,p.y-a.y-t*by) <= hitRadius+a.r+t*(b.r-a.r);
        };
        if (nearTip(from) || nearTip(to)) return true;
        float det = dx*by-dy*bx;
        if (det == 0) return false;
        float t = ((a.x-from.x)*by-(a.y-from.y)*bx)/det;
        float u = ((a.x-from.x)*dy-(a.y-from.y)*dx)/det;
        return t >= 0 && t <= 1 && u >= 0 && u <= 1;
    });
}

CutSweep::CutSweep(const std::vector<Pt>& points,float r):path(points),radius(r){
    if(!path.empty())Build(0,path.size());
}
size_t CutSweep::Build(size_t first,size_t end){
    auto i=nodes.size();nodes.emplace_back();
    Node n{};n.first=first;n.end=end;
    if(end-first<=8){
        Pt a=path[first?first-1:0];
        n.box={a.x,a.y,a.x,a.y};
        for(size_t j=first;j<end;++j){
            auto p=path[j];
            n.box.left=std::min(p.x,n.box.left);n.box.top=std::min(p.y,n.box.top);
            n.box.right=std::max(p.x,n.box.right);n.box.bottom=std::max(p.y,n.box.bottom);
        }
    }else{
        size_t mid=(first+end)/2;
        n.left=Build(first,mid);n.right=Build(mid,end);
        auto a=nodes[n.left].box,b=nodes[n.right].box;
        n.box={std::min(a.left,b.left),std::min(a.top,b.top),std::max(a.right,b.right),std::max(a.bottom,b.bottom)};
    }
    nodes[i]=n;return i;
}
void CutSweep::Query(size_t i,D2D1_RECT_F box,std::vector<size_t>& hits) const{
    const auto& n=nodes[i];auto b=n.box;
    if(b.right<box.left || b.left>box.right || b.top>box.bottom || b.bottom<box.top)return;
    if(n.left){Query(n.left,box,hits);Query(n.right,box,hits);return;}
    for(size_t j=n.first;j<n.end;++j)hits.push_back(j);
}

// Walk each source curve once. Keep its original knots unless a capsule
// actually cuts this span. Merge all removed intervals before emitting pieces.
std::optional<std::vector<Stroke>> CutSweep::Cut(const Stroke& s) const {
    const auto& pts=s.samples;
    if(nodes.empty() || pts.empty())return std::nullopt;
    std::vector<Stroke> out;
    Stroke part;
    part.argb=s.argb;part.baseWidth=s.baseWidth;part.opacity=s.opacity;part.teacher=s.teacher;
    part.isSharpPoly=s.isSharpPoly;part.highlighter=s.highlighter;part.chalk=s.chalk;part.dashed=s.dashed;
    auto finish=[&] {
        if(part.samples.empty())return;
        part.UpdateBounds();out.push_back(part);part.samples.clear();
    };
    std::vector<size_t> hits;
    std::vector<std::pair<float,float>> gaps;
    bool changed=false,cutSpan=false;
    auto clip=[&](InkSample a,InkSample b){
        auto sample=[&](float t){return InkSample{std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t),std::lerp(a.r,b.r,t)};};
        gaps.clear();
        float pad=radius+std::max(a.r,b.r);
        for(auto j:hits){
            Pt from=path[j?j-1:0],to=path[j];
            if(std::max(from.x,to.x)+pad<std::min(a.x,b.x) || std::min(from.x,to.x)-pad>std::max(a.x,b.x) ||
               std::max(from.y,to.y)+pad<std::min(a.y,b.y) || std::min(from.y,to.y)-pad>std::max(a.y,b.y))continue;
            auto dist=[&](float t){
                auto p=sample(t);
                return DistPtSeg(p.x,p.y,from.x,from.y,to.x,to.y)-radius-p.r;
            };
            // On a linear span, distance minus interpolated pressure is convex.
            bool start=dist(0)<=0,end=dist(1)<=0;
            if(start && end){gaps={{0.f,1.f}};break;}
            float inside=start?0.f:1.f;
            if(!start && !end){
                float lo=0,hi=1;
                for(int k=0;k<32;++k){
                    float l=(lo*2+hi)/3,r=(lo+hi*2)/3;
                    if(dist(l)<dist(r))hi=r;else lo=l;
                }
                inside=(lo+hi)*.5f;
                if(dist(inside)>0)continue;
            }
            auto edge=[&](float outside){
                float in=inside;
                for(int k=0;k<24;++k){
                    float t=(in+outside)*.5f;
                    if(dist(t)<=0)in=t;else outside=t;
                }
                return outside;
            };
            gaps.emplace_back(start?0.f:edge(0),end?1.f:edge(1));
        }
        if(gaps.empty()){part.samples.push_back(b);return false;}
        changed=cutSpan=true;
        std::sort(gaps.begin(),gaps.end());
        float cursor=0;
        for(auto [lo,hi]:gaps){
            if(lo>cursor){
                if(part.samples.empty())part.samples.push_back(sample(cursor));
                part.samples.push_back(sample(lo));finish();
            }else if(cursor==0)finish();
            cursor=std::max(cursor,hi);
        }
        if(cursor<1){part.samples.push_back(sample(cursor));part.samples.push_back(b);}
        return false;
    };
    if(pts.size()==1){
        auto p=pts.front();float pad=radius+p.r;
        Query(0,{p.x-pad,p.y-pad,p.x+pad,p.y+pad},hits);
        for(auto j:hits){
            Pt from=path[j?j-1:0],to=path[j];
            if(DistPtSeg(p.x,p.y,from.x,from.y,to.x,to.y)<=pad)return out;
        }
        return std::nullopt;
    }
    for(size_t i=0;i+1<pts.size();++i){
        auto a=pts[i],d=pts[i+1];
        const bool straight=s.isSharpPoly || s.dashed;
        if(straight)a.r=d.r=s.baseWidth/2;
        InkSample b=a,c=d;
        if(!straight){
            auto seg=Segment(s,i);
            b={seg.point1.x,seg.point1.y,seg.point1.radius};
            c={seg.point2.x,seg.point2.y,seg.point2.radius};
        }
        float pad=radius+std::max({a.r,b.r,c.r,d.r});
        hits.clear();
        Query(0,{std::min({a.x,b.x,c.x,d.x})-pad,std::min({a.y,b.y,c.y,d.y})-pad,
                 std::max({a.x,b.x,c.x,d.x})+pad,std::max({a.y,b.y,c.y,d.y})+pad},hits);
        // Defer the first point until we know whether it lies inside the cut.
        if(i==0){
            bool erased=false;
            for(auto j:hits){
                Pt p=path[j?j-1:0],q=path[j];
                if(DistPtSeg(a.x,a.y,p.x,p.y,q.x,q.y)<=radius+a.r){erased=true;break;}
            }
            if(!erased)part.samples.push_back(a);
        }
        if(hits.empty()){part.samples.push_back(d);continue;}
        if(straight){clip(a,d);continue;}
        size_t before=part.samples.size();cutSpan=false;
        Flatten(a,b,c,d,12,clip);
        if(!cutSpan){part.samples.resize(before);part.samples.push_back(d);}
    }
    if(!changed)return std::nullopt;
    finish();return out;
}

bool PointInPolygon(float x, float y, const std::vector<Pt>& poly) {
    if (poly.size() < 3) return false;
    bool inside = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        float xi = poly[i].x, yi = poly[i].y;
        float xj = poly[j].x, yj = poly[j].y;
        bool intersect = ((yi > y) != (yj > y)) &&
            (x < (xj - xi) * (y - yi) / ((yj - yi) != 0.0f ? (yj - yi) : 1e-6f) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

D2D1_RECT_F LassoBounds(const std::vector<Pt>& poly) {
    auto bounds = D2D1::RectF(1e30f,1e30f,-1e30f,-1e30f);
    for (auto p : poly) {
        bounds.left = std::min(bounds.left,p.x); bounds.right = std::max(bounds.right,p.x);
        bounds.top = std::min(bounds.top,p.y); bounds.bottom = std::max(bounds.bottom,p.y);
    }
    return bounds;
}

bool StrokeInLasso(const Stroke& s, const std::vector<Pt>& poly, const D2D1_RECT_F& bounds) {
    const auto& box = s.bounds;
    if (s.samples.empty() || poly.size()<3 || box.right < bounds.left || box.left > bounds.right ||
        box.bottom < bounds.top || box.top > bounds.bottom) return false;
    if(s.image) return PointInPolygon((box.left+box.right)*.5f,(box.top+box.bottom)*.5f,poly);
    double length = 0, inside = 0;
    std::vector<float> cuts;
    WalkPath(s,[&](const InkSample& a, const InkSample& b) {
        float dx=b.x-a.x, dy=b.y-a.y;
        float dist = std::hypot(dx,dy);
        if (dist == 0) return false;
        length += dist;
        cuts.clear();
        cuts.push_back(0); cuts.push_back(1);
        Pt prev = poly.back();
        for (Pt p : poly) {
            float vx=p.x-prev.x, vy=p.y-prev.y, det=dx*vy-dy*vx;
            if (det != 0) {
                float t=((prev.x-a.x)*vy-(prev.y-a.y)*vx)/det;
                float u=((prev.x-a.x)*dy-(prev.y-a.y)*dx)/det;
                if (t>0 && t<1 && u>=0 && u<=1) cuts.push_back(t);
            }
            prev=p;
        }
        std::sort(cuts.begin(),cuts.end());
        for (size_t i=1;i<cuts.size();++i) {
            float t=(cuts[i]+cuts[i-1])*.5f;
            if (PointInPolygon(a.x+dx*t,a.y+dy*t,poly)) inside += dist*(cuts[i]-cuts[i-1]);
        }
        return false;
    });
    if (!length) return PointInPolygon(s.samples[0].x,s.samples[0].y,poly);
    return inside*2 + length*1e-6 >= length;
}

bool StrokeInLasso(const Stroke& s, const std::vector<Pt>& poly) {
    return StrokeInLasso(s,poly,LassoBounds(poly));
}

bool ComputeDocumentBounds(const Document& doc, D2D1_RECT_F& outRect, bool includeTeacher) {
    bool any = false;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const auto& p : doc.pdfPages) {
        any = true;
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x + p.w); y1 = std::max(y1, p.y + p.h);
    }
    for (const auto& s : doc.strokes) {
        if (s.samples.empty() || (s.teacher && !includeTeacher)) continue;
        any = true;
        x0 = std::min(x0, s.bounds.left); y0 = std::min(y0, s.bounds.top);
        x1 = std::max(x1, s.bounds.right); y1 = std::max(y1, s.bounds.bottom);
    }
    if (!any) return false;
    outRect = D2D1::RectF(x0, y0, x1, y1);
    return true;
}

} // namespace ink
