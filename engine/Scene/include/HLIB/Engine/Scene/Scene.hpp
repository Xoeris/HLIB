// HSCENE + HENTITY (ARCHITECTURE §14-§15): entities with generational handles, sparse-set component storage,
// a parent/child hierarchy and versioned .hscene serialization.
#pragma once

#include "HLIB/Engine/Core/Core.hpp"
#include "HLIB/Engine/Core/Json.hpp"
#include "HLIB/Engine/Core/Math.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace HLIB::Engine::ECS {

// 20-bit slot index (+1, so 0 is null) and 12-bit generation: a handle to a destroyed entity never aliases a new one.
struct Entity {
    uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(const Entity&) const = default;
    uint32_t Index() const { return (id & 0xFFFFFu) - 1; }
    uint32_t Generation() const { return id >> 20; }
};

}  // namespace HLIB::Engine::ECS

namespace HLIB::Engine::Components {

using HLIB::Engine::Core::Quat;
using HLIB::Engine::Core::Vec3;

// ── built-in components (serialized) ──
struct Name { std::string value; };
struct EntityId { std::string value; };  // editor / .hzproj string id (e.g. "CubeNode", "CameraNode")
struct Transform {
    Vec3 position;
    Quat rotation;
    Vec3 scale{1, 1, 1};
};
struct MeshRenderer {
    std::string mesh;      // asset name
    std::string material;  // asset name
    std::array<float, 4> color{1, 1, 1, 1};
};
struct Camera {
    float fovY = 0.9f, nearZ = 0.1f, farZ = 1000.0f;
    bool active = false;
};
struct Light {
    enum class Kind { Directional, Point } kind = Kind::Directional;
    Vec3 color{1, 1, 1};
    float intensity = 1.0f;
    float range = 10.0f;  // point lights
};

}  // namespace HLIB::Engine::Components

namespace HLIB::Engine::Scene {

using HLIB::Engine::Core::Mat4;
using HLIB::Engine::ECS::Entity;

constexpr int kSceneFormatVersion = 1;

class Scene {
public:
    Scene();
    ~Scene();
    Scene(Scene&&) noexcept;
    Scene& operator=(Scene&&) noexcept;

    Entity Create(const std::string& name = "");
    void Destroy(Entity e);  // destroys its children too
    bool Valid(Entity e) const;
    size_t Count() const { return alive_; }

    // nullptr when the entity is not valid; replaces an existing component of the same type
    template <class T> T* Add(Entity e, T value = {}) { return Valid(e) ? &Pool<T>().Add(e.Index(), std::move(value)) : nullptr; }
    template <class T> T* Get(Entity e) { return Valid(e) ? FindPool<T>() ? FindPool<T>()->Get(e.Index()) : nullptr : nullptr; }
    template <class T> const T* Get(Entity e) const { return const_cast<Scene*>(this)->Get<T>(e); }
    template <class T> bool Has(Entity e) const { return Get<T>(e) != nullptr; }
    template <class T> void Remove(Entity e) { if (Valid(e)) if (auto* p = FindPool<T>()) p->Remove(e.Index()); }
    // fn(Entity, T&) for every entity that has T
    template <class T, class Fn> void Each(Fn&& fn) {
        if (auto* p = FindPool<T>())
            for (size_t i = 0; i < p->dense.size(); ++i) fn(EntityAt(p->owners[i]), p->dense[i]);
    }

    // hierarchy: SetParent(child, {}) makes it a root; returns false for a cycle or invalid entity
    bool SetParent(Entity child, Entity parent);
    Entity Parent(Entity e) const;
    std::vector<Entity> Children(Entity e) const;
    std::vector<Entity> Roots() const;
    Mat4 WorldMatrix(Entity e) const;  // parent chain of Transforms (missing Transform = identity)
    Entity FindByName(const std::string& name) const;
    Entity FindById(const std::string& id) const;

    HLIB::Engine::Serialization::Json ToJson() const;
    static HLIB::Engine::Core::Result<Scene> FromJson(const HLIB::Engine::Serialization::Json& j);
    HLIB::Engine::Core::Error Save(const std::string& path) const;
    static HLIB::Engine::Core::Result<Scene> Load(const std::string& path);
    // E3: import legacy Editor .hzproj (v1 and v2) into HSCENE / HENTITY
    static HLIB::Engine::Core::Result<Scene> FromHzProjJson(const HLIB::Engine::Serialization::Json& j);
    static HLIB::Engine::Core::Result<Scene> LoadHzProj(const std::string& path);

private:
    struct PoolBase {
        virtual ~PoolBase() = default;
        virtual void Remove(uint32_t index) = 0;
    };
    template <class T>
    struct ComponentPool final : PoolBase {
        std::vector<T> dense;
        std::vector<uint32_t> owners;  // slot index of dense[i]
        std::vector<int32_t> sparse;   // slot index -> dense position, -1 = none
        T& Add(uint32_t index, T value) {
            if (index >= sparse.size()) sparse.resize(index + 1, -1);
            if (sparse[index] >= 0) return dense[(size_t)sparse[index]] = std::move(value);
            sparse[index] = (int32_t)dense.size();
            dense.push_back(std::move(value));
            owners.push_back(index);
            return dense.back();
        }
        T* Get(uint32_t index) { return index < sparse.size() && sparse[index] >= 0 ? &dense[(size_t)sparse[index]] : nullptr; }
        void Remove(uint32_t index) override {
            if (index >= sparse.size() || sparse[index] < 0) return;
            size_t pos = (size_t)sparse[index], last = dense.size() - 1;
            if (pos != last) {  // swap-remove keeps the storage dense
                dense[pos] = std::move(dense[last]);
                owners[pos] = owners[last];
                sparse[owners[pos]] = (int32_t)pos;
            }
            dense.pop_back();
            owners.pop_back();
            sparse[index] = -1;
        }
    };

    template <class T> ComponentPool<T>* FindPool() {
        auto it = pools_.find(typeid(T));
        return it == pools_.end() ? nullptr : static_cast<ComponentPool<T>*>(it->second.get());
    }
    template <class T> ComponentPool<T>& Pool() {
        auto& p = pools_[typeid(T)];
        if (!p) p = std::make_unique<ComponentPool<T>>();
        return *static_cast<ComponentPool<T>*>(p.get());
    }
    Entity EntityAt(uint32_t index) const { return Entity{(generations_[index] << 20) | (index + 1)}; }

    std::vector<uint32_t> generations_;
    std::vector<bool> alive_flags_;
    std::vector<uint32_t> free_;
    std::vector<uint32_t> parent_;  // slot index + 1, 0 = root
    size_t alive_ = 0;
    std::unordered_map<std::type_index, std::unique_ptr<PoolBase>> pools_;
};

}  // namespace HLIB::Engine::Scene
