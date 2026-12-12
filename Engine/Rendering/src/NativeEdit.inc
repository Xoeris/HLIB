// Edit Mode API for HRENDER's native scene (included by NativeScene.cpp).
// Mirrors editor/app/Bridge/viewport/viewport_edit.inc using hzedit::PolyMesh on NativeState.

namespace {

static Mat4 InverseModel(const NativeEntity& e) {
    Vec3 s = e.scl;
    Vec3 is{std::fabs(s.x) > 1e-8f ? 1.0f / s.x : 0.0f,
            std::fabs(s.y) > 1e-8f ? 1.0f / s.y : 0.0f,
            std::fabs(s.z) > 1e-8f ? 1.0f / s.z : 0.0f};
    Mat4 T = Mat4::TRS({-e.pos.x, -e.pos.y, -e.pos.z}, {}, {1, 1, 1});
    Mat4 S = Mat4::TRS({0, 0, 0}, {}, is);
    return S * (RotAxis(0, -e.rot.x) * (RotAxis(1, -e.rot.y) * (RotAxis(2, -e.rot.z) * T)));
}
static Vec3 ToV3(hzedit::P3 p) { return {p.x, p.y, p.z}; }
static hzedit::P3 ToP3(Vec3 p) { return {p.x, p.y, p.z}; }

static bool RaycastEntityLocked(const NativeEntity& e, Vec3 o, Vec3 d, int& outTri, float& outU, float& outV, float& outDist) {
    Mat4 M = ModelMat(e.pos, e.rot, e.scl);
    const auto& dd = e.drawData;
    float best = 1e30f;
    bool hit = false;
    int tri = 0;
    for (size_t t = 0; t + 23 < dd.size(); t += 24, ++tri) {
        Vec3 p0 = M.TransformPoint({dd[t], dd[t + 1], dd[t + 2]});
        Vec3 p1 = M.TransformPoint({dd[t + 8], dd[t + 9], dd[t + 10]});
        Vec3 p2 = M.TransformPoint({dd[t + 16], dd[t + 17], dd[t + 18]});
        Vec3 e1 = p1 - p0, e2 = p2 - p0, pv = HLIB::Engine::Core::Cross(d, e2);
        float det = HLIB::Engine::Core::Dot(e1, pv);
        if (std::fabs(det) < 1e-9f) continue;
        float inv = 1.0f / det;
        Vec3 tv = o - p0;
        float u = HLIB::Engine::Core::Dot(tv, pv) * inv;
        if (u < 0 || u > 1) continue;
        Vec3 qv = HLIB::Engine::Core::Cross(tv, e1);
        float v = HLIB::Engine::Core::Dot(d, qv) * inv;
        if (v < 0 || u + v > 1) continue;
        float dist = HLIB::Engine::Core::Dot(e2, qv) * inv;
        if (dist > 1e-4f && dist < best) {
            best = dist; outTri = tri; outU = u; outV = v; outDist = dist; hit = true;
        }
    }
    return hit;
}

static void SyncPolyLocked(NativeEntity& e) {
    std::vector<int> tris, triFace;
    e.poly.Triangulate(tris, &triFace);
    std::vector<float> pos;
    pos.reserve(e.poly.v.size() * 3);
    for (auto p : e.poly.v) { pos.push_back(p.x); pos.push_back(p.y); pos.push_back(p.z); }
    e.positions = std::move(pos);
    e.faces = std::move(tris);
    if (e.faces.empty()) {
        e.drawData.clear();
    } else {
        e.drawData = BuildDrawData(e.positions, e.faces);
    }
    ++e.rev;
    if (g_nat.edit.on && g_nat.edit.id == e.id) g_nat.edit.triFace = std::move(triFace);
    g_nat.edit.version++;
}

static NativeEntity* EditEntityLocked() {
    if (!g_nat.edit.on) return nullptr;
    return g_nat.Find(g_nat.edit.id);
}

static float UnitsPerPixel(Vec3 at) {
    return 2.0f * std::tan(g_nat.fov * kDeg * 0.5f) * HLIB::Engine::Core::Length(g_nat.Eye() - at) / (float)std::max(g_nat.height, 1);
}

static bool VisibleLocked(const NativeEntity& e, Vec3 wp) {
    if (g_nat.xray || e.faces.empty()) return true;
    Vec3 eye = g_nat.Eye(), d = wp - eye;
    float L = HLIB::Engine::Core::Length(d);
    if (L < 1e-6f) return true;
    d = d * (1.0f / L);
    int tri = 0; float u = 0, v = 0, dist = 0;
    if (!RaycastEntityLocked(e, eye, d, tri, u, v, dist)) return true;
    return dist >= L * (1.0f - 0.004f) - 1e-4f;
}

struct EditScreenPt { float x = 0, y = 0; bool ok = false; };
static std::vector<EditScreenPt> ProjectVertsLocked(const NativeEntity& e, std::vector<Vec3>* world = nullptr) {
    Mat4 model = ModelMat(e.pos, e.rot, e.scl);
    std::vector<EditScreenPt> out(e.poly.v.size());
    if (world) world->resize(e.poly.v.size());
    for (size_t i = 0; i < e.poly.v.size(); ++i) {
        Vec3 w = model.TransformPoint(ToV3(e.poly.v[i]));
        if (world) (*world)[i] = w;
        out[i].ok = ProjectLocked(w, out[i].x, out[i].y);
    }
    return out;
}

static bool NearestEdgeLocked(const NativeEntity& e, float x, float y, float maxPx, int& a, int& b) {
    std::vector<Vec3> W;
    auto S = ProjectVertsLocked(e, &W);
    float best = maxPx;
    a = b = -1;
    for (auto ed : e.poly.Edges()) {
        const auto &p = S[(size_t)ed.first], &q = S[(size_t)ed.second];
        if (!p.ok || !q.ok) continue;
        float d = DistToSegment(x, y, p.x, p.y, q.x, q.y);
        if (d >= best) continue;
        if (!VisibleLocked(e, (W[(size_t)ed.first] + W[(size_t)ed.second]) * 0.5f)) continue;
        best = d; a = ed.first; b = ed.second;
    }
    return a >= 0;
}

static void ApplyEditTransformLocked(NativeEntity& e, float x, float y) {
    auto& st = g_nat.edit;
    auto& P = e.poly;
    for (size_t i = 0; i < P.v.size() && i < st.backup.v.size(); ++i) P.v[i] = st.backup.v[i];
    Mat4 M = ModelMat(e.pos, e.rot, e.scl), Mi = InverseModel(e);
    Vec3 pivot = st.pivotW;
    float psx = 0, psy = 0;
    ProjectLocked(pivot, psx, psy);
    float upp = UnitsPerPixel(pivot);
    Vec3 r, u, fwd;
    g_nat.CameraBasis(r, u, fwd);
    Vec3 A = st.axis == 3 ? HLIB::Engine::Core::Normalize(st.customAxis)
             : st.axis >= 0 ? Vec3{st.axis == 0 ? 1.0f : 0.0f, st.axis == 1 ? 1.0f : 0.0f, st.axis == 2 ? 1.0f : 0.0f}
             : Vec3{0, 0, 0};
    float dx = x - st.mx0, dy = y - st.my0;
    auto forSelected = [&](auto fn) {
        const bool prop = st.prop && st.propW.size() == P.v.size();
        for (size_t i = 0; i < P.v.size(); ++i) {
            float wgt = prop ? st.propW[i] : (i < P.vsel.size() && P.vsel[i]) ? 1.0f : 0.0f;
            if (wgt <= 0.0f) continue;
            Vec3 w = M.TransformPoint(ToV3(P.v[i]));
            Vec3 n = fn(w);
            P.v[i] = ToP3(Mi.TransformPoint(wgt >= 1.0f ? n : w + (n - w) * wgt));
        }
    };
    if (st.tf == 'G') {
        Vec3 d{0, 0, 0};
        if (st.axis >= 0) {
            float t = 0;
            if (st.hasNumeric) t = st.numeric;
            else {
                float ax = 0, ay = 0;
                ProjectLocked(pivot + A, ax, ay);
                float sx = ax - psx, sy = ay - psy, l2 = sx * sx + sy * sy;
                t = l2 > 1e-6f ? (dx * sx + dy * sy) / l2 : 0.0f;
            }
            d = A * t;
        } else {
            d = r * (dx * upp) - u * (dy * upp);
        }
        forSelected([&](Vec3 w) { return w + d; });
    } else if (st.tf == 'S') {
        float d0 = std::hypot(st.mx0 - psx, st.my0 - psy), d1 = std::hypot(x - psx, y - psy);
        float k = st.hasNumeric ? st.numeric : d1 / std::max(d0, 1.0f);
        forSelected([&](Vec3 w) {
            Vec3 o = w - pivot;
            if (st.axis >= 0) return w + A * (HLIB::Engine::Core::Dot(o, A) * (k - 1.0f));
            return pivot + o * k;
        });
    } else if (st.tf == 'R') {
        float ang = 0;
        if (st.hasNumeric) ang = st.numeric * kDeg;
        else {
            float a0 = std::atan2(st.my0 - psy, st.mx0 - psx), a1 = std::atan2(y - psy, x - psx);
            ang = -(a1 - a0);
        }
        Vec3 k = st.axis >= 0 ? A : Vec3{-fwd.x, -fwd.y, -fwd.z};
        float c = std::cos(ang), s = std::sin(ang);
        forSelected([&](Vec3 w) {
            Vec3 o = w - pivot;
            Vec3 rot = o * c + HLIB::Engine::Core::Cross(k, o) * s + k * (HLIB::Engine::Core::Dot(k, o) * (1.0f - c));
            return pivot + rot;
        });
    }
    SyncPolyLocked(e);
}

static void ApplyEditModalOpLocked(NativeEntity& e, float x, float y) {
    auto& st = g_nat.edit;
    e.poly = st.backup;
    if (st.modal == 4) {
        st.amount = st.hasNumeric ? st.numeric : std::clamp((x - st.mx0) / 200.0f, -1.0f, 1.0f);
        e.poly.LoopCut(st.lcA, st.lcB, st.lcCuts, st.amount);
    } else {
        float upp = UnitsPerPixel(st.pivotW);
        st.amount = st.hasNumeric ? st.numeric : std::hypot(x - st.mx0, y - st.my0) * upp;
        if (st.modal == 2) e.poly.Inset(st.amount, 0.0f, st.individual);
        else e.poly.Bevel(st.amount);
    }
    SyncPolyLocked(e);
}

static void ComputePropWeightsLocked(NativeEntity& e) {
    auto& st = g_nat.edit;
    st.propW.clear();
    if (!st.prop) return;
    const auto& P = st.backup;
    Mat4 M = ModelMat(e.pos, e.rot, e.scl);
    std::vector<Vec3> world(P.v.size());
    std::vector<size_t> sel;
    for (size_t i = 0; i < P.v.size(); ++i) {
        world[i] = M.TransformPoint(ToV3(P.v[i]));
        if (i < P.vsel.size() && P.vsel[i]) sel.push_back(i);
    }
    st.propW.assign(P.v.size(), 0.0f);
    float R = std::max(st.propR, 1e-4f);
    for (size_t i = 0; i < P.v.size(); ++i) {
        if (i < P.vsel.size() && P.vsel[i]) { st.propW[i] = 1.0f; continue; }
        float best = R * R;
        for (size_t s : sel) {
            Vec3 d = world[i] - world[s];
            best = std::min(best, HLIB::Engine::Core::Dot(d, d));
        }
        float t = 1.0f - std::sqrt(best) / R;
        st.propW[i] = t > 0.0f ? t * t * (3.0f - 2.0f * t) : 0.0f;
    }
}

static void BeginEditModalLocked(NativeEntity& e, int modal, float x, float y) {
    auto& st = g_nat.edit;
    st.modal = modal;
    st.backup = e.poly;
    st.mx0 = x; st.my0 = y;
    st.hasNumeric = false;
    st.pivotW = ModelMat(e.pos, e.rot, e.scl).TransformPoint(ToV3(e.poly.SelectionCenter()));
    if (modal == 1) ComputePropWeightsLocked(e); else st.propW.clear();
}

}  // namespace

extern "C" {

// ── Polygon meshes ──
HR_API int HR_Vp_SetEntityPoly(const char* id, const float* verts, int vcount,
                               const int* faceSizes, int fcount, const int* indices,
                               const unsigned char* vsel) {
    if (!id || !*id || !verts || vcount <= 0 || (fcount > 0 && (!faceSizes || !indices))) return 0;
    std::vector<int> sizes(faceSizes, faceSizes + std::max(fcount, 0));
    size_t total = 0;
    for (int n : sizes) { if (n < 2) return 0; total += (size_t)n; }
    std::vector<int> idx(indices, indices + total);
    for (int i : idx) if (i < 0 || i >= vcount) return 0;
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, n.scl});
        g_nat.scene.Add<HLIB::Engine::Components::MeshRenderer>(n.handle, {id, "", {n.color[0], n.color[1], n.color[2], n.color[3]}});
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    e->poly.SetFromPolys(std::vector<float>(verts, verts + (size_t)vcount * 3), sizes, idx);
    e->hasPoly = true;
    if (vsel) for (int i = 0; i < vcount; ++i) e->poly.vsel[(size_t)i] = vsel[i] ? 1 : 0;
    auto& st = g_nat.edit;
    if (st.on && st.id == e->id) {
        st.modal = 0;
        st.box = false;
        e->poly.Flush(hzedit::SelVert);
        if (st.mode != hzedit::SelVert) e->poly.Flush((hzedit::SelectMode)st.mode);
    }
    SyncPolyLocked(*e);
    return 1;
}

HR_API int HR_Vp_GetEntityPoly(const char* id, float* verts, int maxVerts, int* faceSizes, int maxFaces,
                               int* indices, int maxIndices, unsigned char* vsel,
                               int* vcount, int* fcount, int* icount) {
    VP_LOCK;
    NativeEntity* e = id ? g_nat.Find(id) : nullptr;
    if (!e) return 0;
    hzedit::PolyMesh tmp;
    const hzedit::PolyMesh* P = &e->poly;
    if (!e->hasPoly) { tmp.SetFromTriangles(e->positions, e->faces); P = &tmp; }
    std::vector<float> v; std::vector<int> s, ix;
    P->GetPolys(v, s, ix);
    if (vcount) *vcount = (int)P->v.size();
    if (fcount) *fcount = (int)s.size();
    if (icount) *icount = (int)ix.size();
    if (!verts || !faceSizes || !indices) return 1;
    if (maxVerts < (int)P->v.size() || maxFaces < (int)s.size() || maxIndices < (int)ix.size()) return 0;
    if (!v.empty()) std::memcpy(verts, v.data(), v.size() * sizeof(float));
    if (!s.empty()) std::memcpy(faceSizes, s.data(), s.size() * sizeof(int));
    if (!ix.empty()) std::memcpy(indices, ix.data(), ix.size() * sizeof(int));
    if (vsel) for (size_t i = 0; i < P->v.size(); ++i) vsel[i] = i < P->vsel.size() ? (unsigned char)P->vsel[i] : 0;
    return 1;
}

// ── Edit Mode lifecycle & info ──
HR_API int HR_Vp_EnterEditMode(const char* id) {
    if (!id || !*id || IsBuiltin(id)) return 0;
    VP_LOCK;
    std::string s(id);
    NativeEntity* e = g_nat.Find(s);
    if (!e || (e->positions.empty() && !e->hasPoly)) return 0;
    if (!e->hasPoly) {
        e->poly.SetFromTriangles(e->positions, e->faces);
        e->hasPoly = true;
    }
    auto& st = g_nat.edit;
    st.on = true;
    st.id = s;
    st.modal = 0;
    st.box = false;
    g_nat.selected = s;
    g_drag.on = false;
    if (e->poly.SelectedVertCount() == 0) e->poly.SelectAll(true);
    e->poly.Flush((hzedit::SelectMode)st.mode);
    SyncPolyLocked(*e);
    return 1;
}

HR_API void HR_Vp_ExitEditMode() {
    VP_LOCK;
    auto& st = g_nat.edit;
    if (NativeEntity* e = EditEntityLocked()) {
        if (st.modal) { e->poly = st.backup; SyncPolyLocked(*e); }
    }
    st.on = false;
    st.modal = 0;
    st.box = false;
}

HR_API int HR_Vp_EditGetInfo(int* out9) {
    VP_LOCK;
    auto& st = g_nat.edit;
    NativeEntity* e = EditEntityLocked();
    if (out9) {
        std::memset(out9, 0, 9 * sizeof(int));
        if (e) {
            const auto& P = e->poly;
            out9[0] = (int)P.v.size(); out9[1] = (int)P.Edges().size(); out9[2] = (int)P.f.size();
            out9[3] = P.SelectedVertCount(); out9[4] = (int)P.esel.size(); out9[5] = (int)P.SelectedFaces().size();
        }
        out9[6] = st.mode; out9[7] = st.on ? 1 : 0; out9[8] = st.modal;
    }
    return (int)st.version;
}

HR_API void HR_Vp_EditSetSelectMode(int mode) {
    VP_LOCK;
    if (mode < 0 || mode > 2) return;
    g_nat.edit.mode = mode;
    if (NativeEntity* e = EditEntityLocked()) { e->poly.Flush((hzedit::SelectMode)mode); g_nat.edit.version++; }
}

// ── Edit Mode selection ──
HR_API int HR_Vp_EditSelectAt(float x, float y, int extend, int loop) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e) return 0;
    auto& P = e->poly;
    auto& st = g_nat.edit;
    auto mode = (hzedit::SelectMode)st.mode;
    int hit = 0;
    if (loop) {
        int a = -1, b = -1;
        if (NearestEdgeLocked(*e, x, y, 14.0f, a, b)) { P.SelectEdgeLoop(a, b, mode, extend != 0); hit = 1; }
    } else if (mode == hzedit::SelVert) {
        std::vector<Vec3> W;
        auto S = ProjectVertsLocked(*e, &W);
        float best = 16.0f * 16.0f;
        int bi = -1;
        for (size_t i = 0; i < S.size(); ++i) {
            if (!S[i].ok) continue;
            float d = (S[i].x - x) * (S[i].x - x) + (S[i].y - y) * (S[i].y - y);
            if (d < best && VisibleLocked(*e, W[i])) { best = d; bi = (int)i; }
        }
        if (bi >= 0) {
            bool was = P.vsel[(size_t)bi] != 0;
            if (!extend) P.SelectAll(false);
            P.vsel[(size_t)bi] = extend ? (was ? 0 : 1) : 1;
            P.Flush(hzedit::SelVert);
            hit = 1;
        }
    } else if (mode == hzedit::SelEdge) {
        int a = -1, b = -1;
        if (NearestEdgeLocked(*e, x, y, 12.0f, a, b)) {
            hzedit::Edge ed = hzedit::MakeEdge(a, b);
            bool was = P.esel.count(ed) > 0;
            if (!extend) P.SelectAll(false);
            if (extend && was) P.esel.erase(ed); else P.esel.insert(ed);
            P.Flush(hzedit::SelEdge);
            hit = 1;
        }
    } else {
        int fi = -1;
        Vec3 o, d;
        RayLocked(x, y, o, d);
        int tri = 0; float u = 0, v = 0, dist = 0;
        if (!g_nat.xray && RaycastEntityLocked(*e, o, d, tri, u, v, dist) && tri < (int)st.triFace.size()) fi = st.triFace[(size_t)tri];
        if (fi < 0) {
            Mat4 model = ModelMat(e->pos, e->rot, e->scl);
            float best = 20.0f * 20.0f;
            for (int k = 0; k < (int)P.f.size(); ++k) {
                float sx = 0, sy = 0;
                if (!ProjectLocked(model.TransformPoint(ToV3(P.FaceCenter(k))), sx, sy)) continue;
                float dd = (sx - x) * (sx - x) + (sy - y) * (sy - y);
                if (dd < best) { best = dd; fi = k; }
            }
        }
        if (fi >= 0) {
            bool was = P.fsel[(size_t)fi] != 0;
            if (!extend) P.SelectAll(false);
            P.fsel[(size_t)fi] = extend ? (was ? 0 : 1) : 1;
            P.Flush(hzedit::SelFace);
            hit = 1;
        }
    }
    if (!hit && !extend) P.SelectAll(false);
    st.version++;
    return hit;
}

HR_API void HR_Vp_EditBoxBegin(float x, float y) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.box = true;
    st.bx0 = st.bx1 = x; st.by0 = st.by1 = y;
}
HR_API void HR_Vp_EditBoxUpdate(float x, float y) {
    VP_LOCK;
    g_nat.edit.bx1 = x; g_nat.edit.by1 = y;
}
HR_API int HR_Vp_EditBoxEnd(int op) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.box = false;
    NativeEntity* e = EditEntityLocked();
    if (!e) return 0;
    auto& P = e->poly;
    float x0 = std::min(st.bx0, st.bx1), x1 = std::max(st.bx0, st.bx1), y0 = std::min(st.by0, st.by1), y1 = std::max(st.by0, st.by1);
    if (op == 0) P.SelectAll(false);
    std::vector<Vec3> W;
    auto S = ProjectVertsLocked(*e, &W);
    std::vector<char> in(S.size());
    for (size_t i = 0; i < S.size(); ++i)
        in[i] = (S[i].ok && S[i].x >= x0 && S[i].x <= x1 && S[i].y >= y0 && S[i].y <= y1 && VisibleLocked(*e, W[i])) ? 1 : 0;
    int n = 0;
    auto mode = (hzedit::SelectMode)st.mode;
    if (mode == hzedit::SelVert) {
        for (size_t i = 0; i < in.size(); ++i) if (in[i]) { P.vsel[i] = op == 2 ? 0 : 1; ++n; }
        P.Flush(hzedit::SelVert);
    } else if (mode == hzedit::SelEdge) {
        for (auto ed : P.Edges()) {
            if (!in[(size_t)ed.first] || !in[(size_t)ed.second]) continue;
            if (op == 2) P.esel.erase(ed); else P.esel.insert(ed);
            ++n;
        }
        P.Flush(hzedit::SelEdge);
    } else {
        Mat4 model = ModelMat(e->pos, e->rot, e->scl);
        for (int k = 0; k < (int)P.f.size(); ++k) {
            Vec3 w = model.TransformPoint(ToV3(P.FaceCenter(k)));
            float sx = 0, sy = 0;
            if (!ProjectLocked(w, sx, sy) || sx < x0 || sx > x1 || sy < y0 || sy > y1) continue;
            if (!VisibleLocked(*e, w)) continue;
            P.fsel[(size_t)k] = op == 2 ? 0 : 1;
            ++n;
        }
        P.Flush(hzedit::SelFace);
    }
    st.version++;
    return n;
}

HR_API void HR_Vp_EditSelectAll(int action) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e) return;
    auto& P = e->poly;
    auto mode = (hzedit::SelectMode)g_nat.edit.mode;
    switch (action) {
        case 0: P.SelectAll(false); break;
        case 1: P.SelectAll(true); P.Flush(mode); break;
        case 2: { bool any = P.SelectedVertCount() > 0; P.SelectAll(!any); if (!any) P.Flush(mode); break; }
        case 3: P.InvertSelection(mode); break;
        case 4: P.SelectLinked(mode); break;
        case 5: P.SelectMore(mode); break;
        case 6: P.SelectLess(mode); break;
        default: break;
    }
    g_nat.edit.version++;
}

// ── Edit Mode modal tools & operators ──
HR_API int HR_Vp_EditTransformBegin(int tool, float x, float y) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e || e->poly.SelectedVertCount() == 0 || (tool != 'G' && tool != 'R' && tool != 'S')) return 0;
    BeginEditModalLocked(*e, 1, x, y);
    g_nat.edit.tf = (char)tool;
    g_nat.edit.axis = -1;
    return 1;
}
HR_API void HR_Vp_EditTransformAxis(int axis) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.axis = (axis == st.axis) ? -1 : std::clamp(axis, -1, 3);
}
HR_API void HR_Vp_EditSetProportional(int on, float radius, float x, float y) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.prop = on != 0;
    if (std::isfinite(radius) && radius > 1e-3f) st.propR = std::min(radius, 1000.0f);
    NativeEntity* e = g_nat.Find(st.id);
    if (e && st.modal == 1) { ComputePropWeightsLocked(*e); ApplyEditTransformLocked(*e, x, y); }
}
HR_API void HR_Vp_EditModalNumeric(float value, int has) {
    VP_LOCK;
    g_nat.edit.hasNumeric = has != 0 && std::isfinite(value);
    g_nat.edit.numeric = value;
}
HR_API void HR_Vp_EditModalUpdate(float x, float y) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e) return;
    if (g_nat.edit.modal == 1) ApplyEditTransformLocked(*e, x, y);
    else if (g_nat.edit.modal >= 2) ApplyEditModalOpLocked(*e, x, y);
}
HR_API void HR_Vp_EditModalConfirm() {
    VP_LOCK;
    g_nat.edit.modal = 0;
    g_nat.edit.backup.Clear();
}
HR_API void HR_Vp_EditModalCancel() {
    VP_LOCK;
    auto& st = g_nat.edit;
    NativeEntity* e = EditEntityLocked();
    if (e && st.modal) { e->poly = st.backup; SyncPolyLocked(*e); }
    st.modal = 0;
    st.backup.Clear();
}
HR_API int HR_Vp_EditExtrude(float x, float y) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e || e->poly.SelectedVertCount() == 0) return 0;
    hzedit::P3 n = e->poly.Extrude((hzedit::SelectMode)g_nat.edit.mode);
    SyncPolyLocked(*e);
    BeginEditModalLocked(*e, 1, x, y);
    auto& st = g_nat.edit;
    st.tf = 'G';
    Mat4 M = ModelMat(e->pos, e->rot, e->scl);
    Vec3 wn = M.TransformPoint(ToV3(n)) - M.TransformPoint({0, 0, 0});
    if (HLIB::Engine::Core::Length(wn) > 1e-6f) { st.axis = 3; st.customAxis = HLIB::Engine::Core::Normalize(wn); } else st.axis = -1;
    return 1;
}
HR_API int HR_Vp_EditInsetBegin(float x, float y, int individual) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e || e->poly.SelectedFaces().empty()) return 0;
    BeginEditModalLocked(*e, 2, x, y);
    g_nat.edit.individual = individual != 0;
    return 1;
}
HR_API int HR_Vp_EditBevelBegin(float x, float y) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e || e->poly.esel.empty()) return 0;
    BeginEditModalLocked(*e, 3, x, y);
    return 1;
}
HR_API int HR_Vp_EditLoopCutBegin(float x, float y, int cuts) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e) return 0;
    int a = -1, b = -1;
    if (!NearestEdgeLocked(*e, x, y, 30.0f, a, b)) return 0;
    BeginEditModalLocked(*e, 4, x, y);
    auto& st = g_nat.edit;
    st.lcA = a; st.lcB = b; st.lcCuts = std::clamp(cuts, 1, 64);
    ApplyEditModalOpLocked(*e, x, y);
    return 1;
}

HR_API int HR_Vp_EditOp(int op, float a, float b, float c, float d) {
    VP_LOCK;
    NativeEntity* e = EditEntityLocked();
    if (!e || g_nat.edit.modal) return 0;
    auto& P = e->poly;
    auto mode = (hzedit::SelectMode)g_nat.edit.mode;
    int result = 1;
    switch (op) {
        case 1: P.Extrude(mode); break;
        case 2: P.Inset(a, b, c != 0); break;
        case 3: P.Bevel(a); break;
        case 4: P.LoopCut((int)c, (int)d, (int)a, b); break;
        case 5: P.Subdivide(std::max(1, (int)a)); break;
        case 6: P.MergeAtCenter(); break;
        case 7: P.MergeCollapse(); break;
        case 8: result = P.MergeByDistance(a > 0 ? a : 0.0001f); break;
        case 9: P.DeleteVerts(); break;
        case 10: P.DeleteEdges(); break;
        case 11: P.DeleteFaces(); break;
        case 12: P.DeleteOnlyFaces(); break;
        case 13: P.DissolveVerts(); break;
        case 14: P.DissolveEdges(); break;
        case 15: P.DissolveFaces(); break;
        case 16: result = P.Fill() ? 1 : 0; break;
        case 17: P.FlipNormals(); break;
        case 18: P.RecalcNormalsOutside(); break;
        case 19: P.TranslateSelected({a, b, c}); break;
        case 21: result = P.BridgeEdgeLoops() ? 1 : 0; break;
        case 22: result = P.Unsubdivide(std::max(1, (int)a)) ? 1 : 0; break;
        case 20: {
            auto faces = P.SelectedFaces();
            if (faces.empty()) { result = 0; break; }
            std::map<int, int> nv;
            std::vector<std::vector<int>> nf;
            for (int fi : faces) {
                std::vector<int> L;
                for (int i : P.f[(size_t)fi]) {
                    auto it = nv.find(i);
                    if (it == nv.end()) { P.v.push_back(P.v[(size_t)i]); it = nv.emplace(i, (int)P.v.size() - 1).first; }
                    L.push_back(it->second);
                }
                nf.push_back(std::move(L));
            }
            P.SelectAll(false);
            for (auto& L : nf) P.f.push_back(std::move(L));
            P.vsel.resize(P.v.size(), 0);
            P.fsel.resize(P.f.size(), 0);
            for (size_t k = P.f.size() - nf.size(); k < P.f.size(); ++k) P.fsel[k] = 1;
            P.Flush(hzedit::SelFace);
            if (mode != hzedit::SelFace) P.Flush(mode == hzedit::SelEdge ? hzedit::SelEdge : hzedit::SelVert);
            break;
        }
        default: result = 0; break;
    }
    SyncPolyLocked(*e);
    return result;
}

HR_API void HR_Vp_EditKnifeSet(const float* pts, int n, float cx, float cy, int on) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.knifeOn = on != 0;
    if (pts && n > 0) st.knife.assign(pts, pts + (size_t)n * 2); else st.knife.clear();
    st.kcx = cx; st.kcy = cy;
}

HR_API int HR_Vp_EditKnifeCut(const float* pts, int n, int through) {
    VP_LOCK;
    auto& st = g_nat.edit;
    st.knifeOn = false;
    st.knife.clear();
    NativeEntity* e = EditEntityLocked();
    if (!e || st.modal || !pts || n < 2) return 0;
    auto& P = e->poly;
    Mat4 model = ModelMat(e->pos, e->rot, e->scl);
    Vec3 eye = g_nat.Eye();
    std::vector<int> cutVerts;
    int cuts = 0;
    for (int s = 0; s + 1 < n; ++s) {
        float x0 = pts[s * 2], y0 = pts[s * 2 + 1], x1 = pts[s * 2 + 2], y1 = pts[s * 2 + 3];
        float sl2 = (x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0);
        if (sl2 < 1.0f) continue;
        Vec3 o0, d0, o1, d1;
        RayLocked(x0, y0, o0, d0);
        RayLocked(x1, y1, o1, d1);
        Vec3 pn = HLIB::Engine::Core::Cross(d0, (o1 + d1) - o0);
        if (HLIB::Engine::Core::Length(pn) < 1e-9f) continue;
        pn = HLIB::Engine::Core::Normalize(pn);
        auto W = [&](int i) { return model.TransformPoint(ToV3(P.v[(size_t)i])); };
        auto along = [&](Vec3 w) {
            float sx = 0, sy = 0;
            if (!ProjectLocked(w, sx, sy)) return -1.0f;
            return ((sx - x0) * (x1 - x0) + (sy - y0) * (y1 - y0)) / sl2;
        };
        std::map<hzedit::Edge, int> made;
        size_t faceCount = P.f.size();
        for (size_t fi = 0; fi < faceCount; ++fi) {
            const auto L = P.f[fi];
            int m = (int)L.size();
            if (m < 3) continue;
            Vec3 nrm{0, 0, 0}, c{0, 0, 0};
            std::vector<Vec3> w((size_t)m);
            for (int i = 0; i < m; ++i) { w[(size_t)i] = W(L[(size_t)i]); c = c + w[(size_t)i]; }
            c = c * (1.0f / (float)m);
            for (int i = 0; i < m; ++i) {
                Vec3 a = w[(size_t)i], b = w[(size_t)((i + 1) % m)];
                nrm.x += (a.y - b.y) * (a.z + b.z);
                nrm.y += (a.z - b.z) * (a.x + b.x);
                nrm.z += (a.x - b.x) * (a.y + b.y);
            }
            if (!through && HLIB::Engine::Core::Dot(nrm, eye - c) <= 0.0f) continue;
            std::vector<float> d((size_t)m);
            for (int i = 0; i < m; ++i) d[(size_t)i] = HLIB::Engine::Core::Dot(pn, w[(size_t)i] - o0);
            struct Site { int vtx; int ei; float t; Vec3 pos; };
            std::vector<Site> sites;
            const float eps = 1e-5f;
            for (int i = 0; i < m; ++i) {
                int j = (i + 1) % m;
                if (std::fabs(d[(size_t)i]) <= eps) { sites.push_back({L[(size_t)i], -1, 0.0f, w[(size_t)i]}); continue; }
                if (std::fabs(d[(size_t)j]) <= eps) continue;
                if ((d[(size_t)i] < 0.0f) != (d[(size_t)j] < 0.0f)) {
                    float t = d[(size_t)i] / (d[(size_t)i] - d[(size_t)j]);
                    sites.push_back({-1, i, t, w[(size_t)i] + (w[(size_t)j] - w[(size_t)i]) * t});
                }
            }
            if (sites.size() != 2) continue;
            float t0 = along(sites[0].pos), t1 = along(sites[1].pos);
            if (t0 < -0.02f || t0 > 1.02f || t1 < -0.02f || t1 > 1.02f) continue;
            int vid[2];
            for (int k = 0; k < 2; ++k) {
                if (sites[k].vtx >= 0) { vid[k] = sites[k].vtx; continue; }
                int a = L[(size_t)sites[k].ei], b = L[(size_t)((sites[k].ei + 1) % m)];
                auto key = hzedit::MakeEdge(a, b);
                auto it = made.find(key);
                if (it != made.end()) { vid[k] = it->second; continue; }
                hzedit::P3 pa = P.v[(size_t)a], pb = P.v[(size_t)b];
                vid[k] = made[key] = P.SplitEdge(a, b, pa + (pb - pa) * sites[k].t);
                cutVerts.push_back(vid[k]);
            }
            if (P.SplitFace((int)fi, vid[0], vid[1])) {
                ++cuts;
                cutVerts.push_back(vid[0]); cutVerts.push_back(vid[1]);
            }
        }
    }
    if (cuts == 0) { SyncPolyLocked(*e); return 0; }
    P.vsel.resize(P.v.size(), 0);
    P.fsel.resize(P.f.size(), 0);
    P.SelectAll(false);
    for (int i : cutVerts) P.vsel[(size_t)i] = 1;
    P.Flush(hzedit::SelVert);
    if (st.mode != hzedit::SelVert) P.Flush((hzedit::SelectMode)st.mode == hzedit::SelEdge ? hzedit::SelEdge : hzedit::SelVert);
    SyncPolyLocked(*e);
    return cuts;
}

}  // extern "C"
