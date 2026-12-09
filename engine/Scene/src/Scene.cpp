#include "HLIB/Engine/Scene/Scene.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

namespace HLIB::Engine::Scene {

using namespace HLIB::Engine::Components;
using HLIB::Engine::Core::Quat;
using HLIB::Engine::Core::Vec3;

using HLIB::Engine::Core::ErrorCode;
using HLIB::Engine::Serialization::Json;
using HLIB::Engine::Core::MakeError;

Scene::Scene() = default;
Scene::~Scene() = default;
Scene::Scene(Scene&&) noexcept = default;
Scene& Scene::operator=(Scene&&) noexcept = default;

Entity Scene::Create(const std::string& name) {
    uint32_t index;
    if (!free_.empty()) {
        index = free_.back();
        free_.pop_back();
    } else {
        index = (uint32_t)generations_.size();
        if (index >= 0xFFFFFu) return {};  // 1M live slots: the handle format's limit
        generations_.push_back(0);
        alive_flags_.push_back(false);
        parent_.push_back(0);
    }
    alive_flags_[index] = true;
    parent_[index] = 0;
    ++alive_;
    Entity e = EntityAt(index);
    if (!name.empty()) Add<Name>(e, {name});
    return e;
}

bool Scene::Valid(Entity e) const {
    if (!e) return false;
    uint32_t i = e.Index();
    return i < generations_.size() && alive_flags_[i] && generations_[i] == e.Generation();
}

void Scene::Destroy(Entity e) {
    if (!Valid(e)) return;
    for (Entity c : Children(e)) Destroy(c);
    uint32_t i = e.Index();
    for (auto& [type, pool] : pools_) pool->Remove(i);
    alive_flags_[i] = false;
    parent_[i] = 0;
    generations_[i] = (generations_[i] + 1) & 0xFFFu;  // old handles stop being valid
    free_.push_back(i);
    --alive_;
}

bool Scene::SetParent(Entity child, Entity parent) {
    if (!Valid(child) || (parent && !Valid(parent))) return false;
    for (Entity p = parent; p; p = Parent(p))
        if (p == child) return false;  // would create a cycle
    parent_[child.Index()] = parent ? parent.Index() + 1 : 0;
    return true;
}

Entity Scene::Parent(Entity e) const {
    if (!Valid(e) || parent_[e.Index()] == 0) return {};
    return EntityAt(parent_[e.Index()] - 1);
}

std::vector<Entity> Scene::Children(Entity e) const {
    std::vector<Entity> out;
    if (!Valid(e)) return out;
    for (uint32_t i = 0; i < parent_.size(); ++i)  // shortcut: O(n) scan; keep child lists when scenes reach 10k+ entities
        if (alive_flags_[i] && parent_[i] == e.Index() + 1) out.push_back(EntityAt(i));
    return out;
}

std::vector<Entity> Scene::Roots() const {
    std::vector<Entity> out;
    for (uint32_t i = 0; i < parent_.size(); ++i)
        if (alive_flags_[i] && parent_[i] == 0) out.push_back(EntityAt(i));
    return out;
}

Mat4 Scene::WorldMatrix(Entity e) const {
    Mat4 local;
    if (const Transform* t = Get<Transform>(e)) local = Mat4::TRS(t->position, t->rotation, t->scale);
    Entity p = Parent(e);
    return p ? WorldMatrix(p) * local : local;
}

Entity Scene::FindByName(const std::string& name) const {
    auto* self = const_cast<Scene*>(this);
    Entity found;
    self->Each<Name>([&](Entity e, Name& n) { if (!found && n.value == name) found = e; });
    return found;
}

Entity Scene::FindById(const std::string& id) const {
    auto* self = const_cast<Scene*>(this);
    Entity found;
    self->Each<EntityId>([&](Entity e, EntityId& eid) { if (!found && eid.value == id) found = e; });
    return found;
}

// ── serialization ──
// A float written as the shortest decimal that reads back to the same float ("0.46", not "0.46000000834465027")
static Json F(float x) {
    char b[32];
    for (int prec = 6; prec <= 9; ++prec) {
        std::snprintf(b, sizeof b, "%.*g", prec, (double)x);
        if (std::strtof(b, nullptr) == x) break;
    }
    return Json(std::strtod(b, nullptr));
}
static Json Arr(std::initializer_list<float> v) {
    Json a = Json::Array();
    for (float x : v) a.Push(F(x));
    return a;
}
static bool ReadFloats(const Json& j, float* out, size_t n) {
    if (!j.IsArray() || j.Size() != n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (!j[i].IsNumber()) return false;
        out[i] = (float)j[i].Num();
    }
    return true;
}

Json Scene::ToJson() const {
    Json root = Json::Object();
    root.Set("format", "hscene");
    root.Set("version", kSceneFormatVersion);
    Json list = Json::Array();
    std::map<uint32_t, int> fileIndex;  // slot index -> position in the file
    // depth-first from the roots, so a parent is always written before its children
    std::function<void(Entity, int)> write = [&](Entity e, int parentPos) {
        Json o = Json::Object();
        if (parentPos >= 0) o.Set("parent", parentPos);
        if (auto* n = Get<Name>(e)) o.Set("name", n->value);
        if (auto* eid = Get<EntityId>(e)) o.Set("id", eid->value);
        if (auto* t = Get<Transform>(e)) {
            Json& tj = o.Set("transform", Json::Object());
            tj.Set("position", Arr({t->position.x, t->position.y, t->position.z}));
            tj.Set("rotation", Arr({t->rotation.x, t->rotation.y, t->rotation.z, t->rotation.w}));
            tj.Set("scale", Arr({t->scale.x, t->scale.y, t->scale.z}));
        }
        if (auto* m = Get<MeshRenderer>(e)) {
            Json& mj = o.Set("meshRenderer", Json::Object());
            mj.Set("mesh", m->mesh);
            mj.Set("material", m->material);
            mj.Set("color", Arr({m->color[0], m->color[1], m->color[2], m->color[3]}));
        }
        if (auto* c = Get<Camera>(e)) {
            Json& cj = o.Set("camera", Json::Object());
            cj.Set("fovY", F(c->fovY));
            cj.Set("near", F(c->nearZ));
            cj.Set("far", F(c->farZ));
            cj.Set("active", c->active);
        }
        if (auto* l = Get<Light>(e)) {
            Json& lj = o.Set("light", Json::Object());
            lj.Set("kind", l->kind == Light::Kind::Point ? "point" : "directional");
            lj.Set("color", Arr({l->color.x, l->color.y, l->color.z}));
            lj.Set("intensity", F(l->intensity));
            lj.Set("range", F(l->range));
        }
        int pos = (int)list.Size();
        list.Push(std::move(o));
        fileIndex[e.Index()] = pos;
        for (Entity c : Children(e)) write(c, pos);
    };
    for (Entity r : Roots()) write(r, -1);
    root.Set("entities", std::move(list));
    return root;
}

HLIB::Engine::Core::Result<Scene> Scene::FromJson(const Json& j) {
    if (!j.IsObject() || j["format"].Str() != "hscene") return MakeError(ErrorCode::InvalidArgument, "not an .hscene document (missing \"format\": \"hscene\")");
    int version = (int)j["version"].Num(-1);
    if (version < 1) return MakeError(ErrorCode::InvalidArgument, ".hscene has no valid version");
    if (version > kSceneFormatVersion)
        return MakeError(ErrorCode::NotSupported, ".hscene version " + std::to_string(version) + " is newer than this engine supports (" + std::to_string(kSceneFormatVersion) + ")");
    const Json& list = j["entities"];
    if (!list.IsArray()) return MakeError(ErrorCode::InvalidArgument, ".hscene \"entities\" must be an array");

    Scene s;
    std::vector<Entity> made;
    for (size_t i = 0; i < list.Size(); ++i) {
        const Json& o = list[i];
        auto bad = [&](const std::string& what) { return MakeError(ErrorCode::InvalidArgument, "entity " + std::to_string(i) + ": " + what); };
        if (!o.IsObject()) return bad("must be an object");
        Entity e = s.Create(o["name"].Str());
        if (o.Has("id") && !o["id"].Str().empty()) s.Add<EntityId>(e, {o["id"].Str()});
        made.push_back(e);
        if (o.Has("parent")) {
            double p = o["parent"].Num(-1);
            if (p < 0 || p >= (double)i || p != (double)(int)p) return bad("parent must be the index of an earlier entity");
            s.SetParent(e, made[(size_t)p]);
        }
        if (o.Has("transform")) {
            const Json& tj = o["transform"];
            Transform t;
            float pos[3], rot[4], sc[3];
            if (!ReadFloats(tj["position"], pos, 3) || !ReadFloats(tj["rotation"], rot, 4) || !ReadFloats(tj["scale"], sc, 3))
                return bad("transform needs position[3], rotation[4] and scale[3]");
            t.position = {pos[0], pos[1], pos[2]};
            t.rotation = {rot[0], rot[1], rot[2], rot[3]};
            t.scale = {sc[0], sc[1], sc[2]};
            s.Add<Transform>(e, t);
        }
        if (o.Has("meshRenderer")) {
            const Json& mj = o["meshRenderer"];
            MeshRenderer m{mj["mesh"].Str(), mj["material"].Str(), {1, 1, 1, 1}};
            if (mj.Has("color") && !ReadFloats(mj["color"], m.color.data(), 4)) return bad("meshRenderer.color needs 4 numbers");
            s.Add<MeshRenderer>(e, m);
        }
        if (o.Has("camera")) {
            const Json& cj = o["camera"];
            s.Add<Camera>(e, {(float)cj["fovY"].Num(0.9), (float)cj["near"].Num(0.1), (float)cj["far"].Num(1000), cj["active"].Bool(false)});
        }
        if (o.Has("light")) {
            const Json& lj = o["light"];
            Light l;
            l.kind = lj["kind"].Str() == "point" ? Light::Kind::Point : Light::Kind::Directional;
            float c[3] = {1, 1, 1};
            if (lj.Has("color") && !ReadFloats(lj["color"], c, 3)) return bad("light.color needs 3 numbers");
            l.color = {c[0], c[1], c[2]};
            l.intensity = (float)lj["intensity"].Num(1);
            l.range = (float)lj["range"].Num(10);
            s.Add<Light>(e, l);
        }
    }
    return s;
}

HLIB::Engine::Core::Error Scene::Save(const std::string& path) const {
    std::string text = ToJson().Dump(2) + "\n";
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return MakeError(ErrorCode::IoError, "cannot write " + tmp);
        f << text;
        if (!f) return MakeError(ErrorCode::IoError, "write failed for " + tmp);
    }
    // write-then-rename: an interrupted save never leaves a half-written scene in place
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        return MakeError(ErrorCode::IoError, "cannot replace " + path);
    }
    return {};
}

HLIB::Engine::Core::Result<Scene> Scene::Load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return MakeError(ErrorCode::IoError, "cannot read " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    auto j = Json::Parse(ss.str());
    if (!j) return MakeError(j.Err().code, path + ": " + j.Err().message);
    auto s = FromJson(j.Value());
    if (!s) return MakeError(s.Err().code, path + ": " + s.Err().message);
    return s;
}

// ── E3: .hzproj (v1 and v2) import into HSCENE / HENTITY ──
static Quat EulerDegToQuat(float rxDeg, float ryDeg, float rzDeg) {
    constexpr float kDeg = 3.14159265358979323846f / 180.0f;
    // matches legacy Entity::Model(): RotZ * RotY * RotX
    Quat qx = Quat::AxisAngle({1, 0, 0}, rxDeg * kDeg);
    Quat qy = Quat::AxisAngle({0, 1, 0}, ryDeg * kDeg);
    Quat qz = Quat::AxisAngle({0, 0, 1}, rzDeg * kDeg);
    auto mul = [](const Quat& a, const Quat& b) -> Quat {
        return {
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        };
    };
    return mul(qz, mul(qy, qx));
}

static Transform ReadHzTransform(const Json& transforms, const std::string& id, Vec3 defPos = {0, 0, 0}) {
    Transform t;
    t.position = defPos;
    if (!transforms.IsObject() || !transforms.Has(id)) return t;
    const Json& arr = transforms[id];
    if (!arr.IsArray() || arr.Size() < 9) return t;
    t.position = {(float)arr[0].Num(defPos.x), (float)arr[1].Num(defPos.y), (float)arr[2].Num(defPos.z)};
    t.rotation = EulerDegToQuat((float)arr[3].Num(0), (float)arr[4].Num(0), (float)arr[5].Num(0));
    t.scale = {(float)arr[6].Num(1), (float)arr[7].Num(1), (float)arr[8].Num(1)};
    return t;
}

HLIB::Engine::Core::Result<Scene> Scene::FromHzProjJson(const Json& j) {
    if (!j.IsObject()) return MakeError(ErrorCode::InvalidArgument, ".hzproj root must be a JSON object");
    int ver = (int)j["Version"].Num(0);
    if (ver < 1 || ver > 2)
        return MakeError(ErrorCode::NotSupported, ".hzproj Version " + std::to_string(ver) + " is not supported (expected 1 or 2)");

    Scene s;
    const Json& transforms = j["Transforms"];
    std::map<std::string, Entity> byId;
    std::vector<std::pair<Entity, std::string>> pendingParents;

    // Mesh objects: v1 had a single CubeNode at the top level; v2 has Objects[]
    if (ver == 1 || !j["Objects"].IsArray() || j["Objects"].Size() == 0) {
        if (ver == 1) {
            Entity cube = s.Create("Cube");
            s.Add<EntityId>(cube, {"CubeNode"});
            s.Add<Transform>(cube, ReadHzTransform(transforms, "CubeNode", {0, 0.5f, 0}));
            s.Add<MeshRenderer>(cube, {"cube", "", {0.82f, 0.45f, 0.14f, 1.0f}});
            byId["CubeNode"] = cube;
        }
    }
    if (j["Objects"].IsArray()) {
        const Json& objs = j["Objects"];
        for (size_t i = 0; i < objs.Size(); ++i) {
            const Json& o = objs[i];
            if (!o.IsObject()) continue;
            std::string id = o["Id"].Str();
            std::string name = o["Name"].Str();
            if (id.empty()) id = "Object_" + std::to_string(i);
            if (name.empty()) name = id;
            Entity e = s.Create(name);
            s.Add<EntityId>(e, {id});
            s.Add<Transform>(e, ReadHzTransform(transforms, id));
            MeshRenderer mr;
            mr.mesh = o["Primitive"].Str().empty() ? "cube" : o["Primitive"].Str();
            if (o["Color"].IsArray() && o["Color"].Size() >= 3) {
                mr.color = {(float)o["Color"][0].Num(0.8), (float)o["Color"][1].Num(0.8), (float)o["Color"][2].Num(0.8),
                            o["Color"].Size() >= 4 ? (float)o["Color"][3].Num(1.0) : 1.0f};
            }
            s.Add<MeshRenderer>(e, mr);
            byId[id] = e;
            std::string pid = o["ParentId"].Str();
            if (!pid.empty()) pendingParents.push_back({e, pid});
        }
    }

    // Built-in camera & additional cameras
    std::string activeCam = j["ActiveCamera"].Str().empty() ? "CameraNode" : j["ActiveCamera"].Str();
    const Json& builtinNames = j["BuiltinNames"];
    auto bname = [&](const std::string& id, const std::string& def) {
        return (builtinNames.IsObject() && builtinNames.Has(id) && !builtinNames[id].Str().empty()) ? builtinNames[id].Str() : def;
    };
    if (!j["BuiltinCameraDeleted"].Bool(false)) {
        Entity cam = s.Create(bname("CameraNode", "Camera"));
        s.Add<EntityId>(cam, {"CameraNode"});
        s.Add<Transform>(cam, ReadHzTransform(transforms, "CameraNode", {0, 1.5f, 4.0f}));
        s.Add<Camera>(cam, {0.9f, 0.05f, 1000.0f, activeCam == "CameraNode"});
        byId["CameraNode"] = cam;
    }
    if (j["Cameras"].IsArray()) {
        const Json& cams = j["Cameras"];
        for (size_t i = 0; i < cams.Size(); ++i) {
            const Json& c = cams[i];
            if (!c.IsObject()) continue;
            std::string id = c["Id"].Str();
            std::string name = c["Name"].Str().empty() ? (id.empty() ? "Camera" : id) : c["Name"].Str();
            if (id.empty()) id = "Camera_" + std::to_string(i);
            Entity e = s.Create(name);
            s.Add<EntityId>(e, {id});
            s.Add<Transform>(e, ReadHzTransform(transforms, id));
            s.Add<Camera>(e, {0.9f, 0.05f, 1000.0f, activeCam == id});
            byId[id] = e;
        }
    }

    // Built-in directional sun light & additional lights
    if (!j["BuiltinLightDeleted"].Bool(false)) {
        Entity sun = s.Create(bname("LightNode", "Directional Light"));
        s.Add<EntityId>(sun, {"LightNode"});
        s.Add<Transform>(sun, ReadHzTransform(transforms, "LightNode", {2.0f, 3.0f, -0.5f}));
        s.Add<Light>(sun, {Light::Kind::Directional, {1, 0.98f, 0.95f}, 1.0f, 100.0f});
        byId["LightNode"] = sun;
    }
    if (j["Lights"].IsArray()) {
        const Json& lights = j["Lights"];
        for (size_t i = 0; i < lights.Size(); ++i) {
            const Json& l = lights[i];
            if (!l.IsObject()) continue;
            std::string id = l["Id"].Str();
            std::string name = l["Name"].Str().empty() ? (id.empty() ? "Light" : id) : l["Name"].Str();
            if (id.empty()) id = "Light_" + std::to_string(i);
            Entity e = s.Create(name);
            s.Add<EntityId>(e, {id});
            s.Add<Transform>(e, ReadHzTransform(transforms, id));
            Light lc;
            std::string kind = l["Type"].Str().empty() ? "Point" : l["Type"].Str();
            lc.kind = (kind == "Sun" || kind == "Directional") ? Light::Kind::Directional : Light::Kind::Point;
            if (l["Color"].IsArray() && l["Color"].Size() >= 3)
                lc.color = {(float)l["Color"][0].Num(1), (float)l["Color"][1].Num(1), (float)l["Color"][2].Num(1)};
            lc.intensity = (float)l["Power"].Num(1.0);
            s.Add<Light>(e, lc);
            byId[id] = e;
        }
    }

    for (auto& [child, pid] : pendingParents) {
        if (auto it = byId.find(pid); it != byId.end()) s.SetParent(child, it->second);
    }
    return s;
}

HLIB::Engine::Core::Result<Scene> Scene::LoadHzProj(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return MakeError(ErrorCode::IoError, "cannot read " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    auto j = Json::Parse(ss.str());
    if (!j) return MakeError(j.Err().code, path + ": " + j.Err().message);
    auto s = FromHzProjJson(j.Value());
    if (!s) return MakeError(s.Err().code, path + ": " + s.Err().message);
    return s;
}

}  // namespace HLIB::Engine::Scene
