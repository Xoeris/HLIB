#include "Check.hpp"
#include "HLIB/Engine/Core/Json.hpp"
#include "HLIB/Engine/Scene/Scene.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>

using namespace HLIB::Engine::Scene;
using namespace HLIB::Engine::ECS;
using namespace HLIB::Engine::Components;
using HLIB::Engine::Serialization::Json;

static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
    // ── JSON ──
    {
        auto j = Json::Parse(R"({"a": [1, 2.5, -3e2], "s": "x\né😀", "t": true, "n": null, "o": {}})");
        CHECK(j.Ok());
        CHECK(j->Size() == 5 && (*j)["a"][1].Num() == 2.5 && (*j)["a"][2].Num() == -300);
        CHECK((*j)["s"].Str() == "x\n\xc3\xa9\xf0\x9f\x98\x80");
        auto again = Json::Parse(j->Dump());
        CHECK(again.Ok() && again->Dump() == j->Dump());
        CHECK(Json(0.1).Dump() == "0.1");
        auto bad = Json::Parse("{\"a\": [1, 2,]}");
        CHECK(!bad.Ok() && bad.Err().message.find("1:13") != std::string::npos);
        CHECK(!Json::Parse("[1] x").Ok());
        CHECK(!Json::Parse("\"open").Ok());
    }

    // ── entities and components ──
    Scene s;
    Entity a = s.Create("A"), b = s.Create("B");
    CHECK(s.Count() == 2 && s.Valid(a) && s.Valid(b) && !(a == b));
    CHECK(s.Add<Transform>(a, {{1, 2, 3}, {}, {1, 1, 1}}) != nullptr);
    CHECK(s.Has<Transform>(a) && !s.Has<Transform>(b));
    CHECK(s.Get<Name>(b) && s.Get<Name>(b)->value == "B");
    s.Remove<Name>(b);
    CHECK(!s.Has<Name>(b) && s.Has<Name>(a));
    int count = 0;
    s.Each<Name>([&](Entity, Name&) { ++count; });
    CHECK(count == 1);

    // stale handles never alias a reused slot
    s.Destroy(b);
    CHECK(!s.Valid(b) && s.Count() == 1);
    Entity c = s.Create("C");
    CHECK(c.Index() == b.Index() && !(c == b) && s.Valid(c) && !s.Valid(b));
    CHECK(s.Add<Transform>(b) == nullptr);  // adding to a destroyed entity fails instead of writing to C
    CHECK(!s.Has<Transform>(c));

    // ── hierarchy and world matrices ──
    Scene h;
    Entity root = h.Create("root"), arm = h.Create("arm"), hand = h.Create("hand");
    h.Add<Transform>(root, {{10, 0, 0}, Quat::AxisAngle({0, 1, 0}, 3.14159265f / 2), {2, 2, 2}});
    h.Add<Transform>(arm, {{1, 0, 0}, {}, {1, 1, 1}});
    h.Add<Transform>(hand, {{0, 1, 0}, {}, {1, 1, 1}});
    CHECK(h.SetParent(arm, root) && h.SetParent(hand, arm));
    CHECK(!h.SetParent(root, hand));  // cycle rejected
    CHECK(h.Parent(hand) == arm && h.Children(root).size() == 1 && h.Roots().size() == 1);
    // root: translate 10, rotate 90 deg about Y, scale 2 -> arm at local x=1 lands at world (10, 0, -2)
    Vec3 p = h.WorldMatrix(arm).TransformPoint({0, 0, 0});
    CHECK(Near(p.x, 10) && Near(p.y, 0) && Near(p.z, -2));
    Vec3 q = h.WorldMatrix(hand).TransformPoint({0, 0, 0});
    CHECK(Near(q.x, 10) && Near(q.y, 2) && Near(q.z, -2));
    h.Destroy(arm);  // takes the hand with it
    CHECK(h.Count() == 1 && !h.Valid(hand));

    // ── save / restore (Phase 06 completion criterion) ──
    Scene w;
    Entity cam = w.Create("Camera");
    w.Add<Transform>(cam, {{0, 5, 20}, {}, {1, 1, 1}});
    w.Add<Camera>(cam, {0.8f, 0.5f, 500, true});
    Entity sun = w.Create("Sun");
    w.Add<Light>(sun, {Light::Kind::Directional, {1, 0.95f, 0.8f}, 3, 10});
    Entity city = w.Create("City");
    for (int i = 0; i < 3; ++i) {
        Entity t = w.Create("Tower " + std::to_string(i));
        w.Add<Transform>(t, {{i * 18.0f, 0, 0}, Quat::AxisAngle({0, 1, 0}, 0.3f * i), {11, 20.0f + i, 11}});
        w.Add<MeshRenderer>(t, {"building_lod0", "Building", {0.8f, 0.7f, 0.6f, 1}});
        w.SetParent(t, city);
    }
    const char* path = "test_scene.hscene";
    CHECK(w.Save(path).Ok());
    auto loaded = Scene::Load(path);
    if (!loaded) std::printf("%s\n", loaded.Err().ToString().c_str());
    CHECK(loaded.Ok());
    if (loaded) {
        CHECK(loaded->Count() == w.Count());
        CHECK(loaded->ToJson().Dump() == w.ToJson().Dump());  // identical after a round trip
        Entity t2 = loaded->FindByName("Tower 2");
        CHECK(t2 && loaded->Parent(t2) == loaded->FindByName("City"));
        Vec3 wp = loaded->WorldMatrix(t2).TransformPoint({0, 1, 0});
        Vec3 ep = w.WorldMatrix(w.FindByName("Tower 2")).TransformPoint({0, 1, 0});
        CHECK(Near(wp.x, ep.x) && Near(wp.y, ep.y) && Near(wp.z, ep.z));
        CHECK(loaded->Get<Camera>(loaded->FindByName("Camera"))->active);
    }
    std::remove(path);

    // ── versioning and malformed input ──
    auto fromText = [](const char* t) { return Scene::FromJson(Json::Parse(t).Value()); };
    CHECK(fromText(R"({"format":"hscene","version":1,"entities":[]})").Ok());
    auto newer = fromText(R"({"format":"hscene","version":99,"entities":[]})");
    CHECK(!newer.Ok() && newer.Err().code == HLIB::Engine::Core::ErrorCode::NotSupported);
    CHECK(!fromText(R"({"format":"other","version":1,"entities":[]})").Ok());
    CHECK(!fromText(R"({"format":"hscene","version":1,"entities":[{"parent":0}]})").Ok());  // parent must be earlier
    CHECK(!fromText(R"({"format":"hscene","version":1,"entities":[{"transform":{"position":[1,2]}}]})").Ok());
    CHECK(!Scene::Load("/nonexistent/x.hscene").Ok());

    // ── E3: .hzproj (v1 and v2) import into HSCENE / HENTITY ──
    {
        auto v1 = Scene::FromHzProjJson(Json::Parse(R"({
            "Version": 1,
            "Transforms": { "CubeNode": [1.5, 2.0, -3.0, 0, 90, 0, 2, 2, 2] }
        })").Value());
        CHECK(v1.Ok());
        if (v1) {
            Entity cube = v1->FindById("CubeNode");
            CHECK(cube && v1->Has<MeshRenderer>(cube) && v1->Get<MeshRenderer>(cube)->mesh == "cube");
            auto* tr = v1->Get<Transform>(cube);
            CHECK(tr && Near(tr->position.x, 1.5f) && Near(tr->position.y, 2.0f) && Near(tr->scale.x, 2.0f));
            CHECK(v1->FindById("CameraNode") && v1->FindById("LightNode"));
        }

        auto v2 = Scene::FromHzProjJson(Json::Parse(R"({
            "Version": 2,
            "Transforms": {
                "RootBox": [10, 0, 0, 0, 0, 0, 1, 1, 1],
                "ChildBox": [0, 2, 0, 0, 0, 0, 1, 1, 1],
                "PtLight": [3, 4, 5, 0, 0, 0, 1, 1, 1]
            },
            "Objects": [
                { "Id": "RootBox", "Name": "Root", "Primitive": "cube", "Color": [0.9, 0.2, 0.1] },
                { "Id": "ChildBox", "Name": "Child", "Primitive": "sphere", "Color": [0.1, 0.8, 0.3], "ParentId": "RootBox" }
            ],
            "Lights": [
                { "Id": "PtLight", "Name": "Lamp", "Type": "Point", "Color": [1, 0.9, 0.7], "Power": 500 }
            ],
            "BuiltinCameraDeleted": true
        })").Value());
        CHECK(v2.Ok());
        if (v2) {
            Entity root = v2->FindById("RootBox");
            Entity child = v2->FindById("ChildBox");
            CHECK(root && child && v2->Parent(child) == root);
            Vec3 cw = v2->WorldMatrix(child).TransformPoint({0, 0, 0});
            CHECK(Near(cw.x, 10) && Near(cw.y, 2) && Near(cw.z, 0));
            CHECK(!v2->FindById("CameraNode"));  // BuiltinCameraDeleted respected
            Entity lamp = v2->FindById("PtLight");
            CHECK(lamp && v2->Get<Light>(lamp) && v2->Get<Light>(lamp)->kind == Light::Kind::Point);
            // round-trip imported .hzproj through .hscene JSON
            auto rt = Scene::FromJson(v2->ToJson());
            CHECK(rt.Ok() && rt->FindById("ChildBox") && rt->Parent(rt->FindById("ChildBox")) == rt->FindById("RootBox"));
        }
    }
    return Checks::Exit();
}
