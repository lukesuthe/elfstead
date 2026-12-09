// Kestrel ECS: a small sparse-set entity-component registry.
//
//   Registry reg;
//   Entity e = reg.create();
//   reg.add<Transform>(e).position = {0, 1, 0};
//   reg.view<Transform, RigidBody>([](Entity e, Transform& t, RigidBody& rb) { ... });
//
// Components can be any movable type. Each component type lives in its own
// densely packed array, so iterating one type is cache friendly.
//
// Rules: do not add or remove components of a type, or create/destroy entities,
// from inside a view() callback over that type. Collect the entities and
// apply the changes after the view returns.
#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace ke {

using Entity = std::uint32_t;
constexpr Entity NullEntity = 0xFFFFFFFFu;

namespace detail {
inline std::size_t& typeCounter() {
    static std::size_t counter = 0;
    return counter;
}
template <class T>
std::size_t typeId() {
    static const std::size_t id = typeCounter()++;
    return id;
}

struct IPool {
    virtual ~IPool() = default;
    virtual void remove(Entity e) = 0;
    virtual bool has(Entity e) const = 0;
    virtual void clear() = 0;
};

template <class T>
struct Pool final : IPool {
    static constexpr std::uint32_t Npos = 0xFFFFFFFFu;
    std::vector<std::uint32_t> sparse; // entity -> index into dense/data
    std::vector<Entity> dense;         // index -> entity
    std::vector<T> data;               // index -> component

    bool has(Entity e) const override { return e < sparse.size() && sparse[e] != Npos; }

    template <class... Args>
    T& emplace(Entity e, Args&&... args) {
        if (has(e)) {
            data[sparse[e]] = T{std::forward<Args>(args)...};
            return data[sparse[e]];
        }
        if (e >= sparse.size()) sparse.resize(static_cast<std::size_t>(e) + 1, Npos);
        sparse[e] = static_cast<std::uint32_t>(dense.size());
        dense.push_back(e);
        data.push_back(T{std::forward<Args>(args)...});
        return data.back();
    }
    void remove(Entity e) override {
        if (!has(e)) return;
        std::uint32_t idx = sparse[e];
        std::uint32_t last = static_cast<std::uint32_t>(dense.size() - 1);
        if (idx != last) { // swap-remove keeps the arrays dense
            data[idx] = std::move(data[last]);
            dense[idx] = dense[last];
            sparse[dense[idx]] = idx;
        }
        data.pop_back();
        dense.pop_back();
        sparse[e] = Npos;
    }
    void clear() override {
        sparse.clear();
        dense.clear();
        data.clear();
    }
    T& get(Entity e) {
        assert(has(e));
        return data[sparse[e]];
    }
};
} // namespace detail

class Registry {
public:
    Entity create() {
        Entity e;
        if (!free_.empty()) {
            e = free_.back();
            free_.pop_back();
        } else {
            e = static_cast<Entity>(alive_.size());
            alive_.push_back(false);
        }
        alive_[e] = true;
        ++count_;
        return e;
    }

    // Removes every component and recycles the id.
    void destroy(Entity e) {
        if (!valid(e)) return;
        for (auto& p : pools_)
            if (p) p->remove(e);
        alive_[e] = false;
        free_.push_back(e);
        --count_;
    }

    // Destroys every entity.
    void clear() {
        for (auto& p : pools_)
            if (p) p->clear();
        alive_.clear();
        free_.clear();
        count_ = 0;
    }

    bool valid(Entity e) const { return e < alive_.size() && alive_[e]; }
    std::size_t size() const { return count_; }

    template <class T, class... Args>
    T& add(Entity e, Args&&... args) {
        assert(valid(e));
        return pool<T>().emplace(e, std::forward<Args>(args)...);
    }
    template <class T>
    void remove(Entity e) { pool<T>().remove(e); }
    template <class T>
    bool has(Entity e) const {
        const auto* p = poolPtr<T>();
        return p && p->has(e);
    }
    template <class T>
    T& get(Entity e) { return pool<T>().get(e); }
    template <class T>
    T* tryGet(Entity e) {
        auto& p = pool<T>();
        return p.has(e) ? &p.get(e) : nullptr;
    }
    template <class T>
    std::size_t count() const {
        const auto* p = poolPtr<T>();
        return p ? p->dense.size() : 0;
    }

    // Calls fn(Entity, First&, Rest&...) for every entity that has all the listed components.
    template <class First, class... Rest, class Fn>
    void view(Fn&& fn) {
        auto& first = pool<First>();
        // Iterate backwards so a callback may safely remove the *current* entity's First component.
        for (std::size_t i = first.dense.size(); i-- > 0;) {
            if (i >= first.dense.size()) continue;
            Entity e = first.dense[i];
            if ((pool<Rest>().has(e) && ...)) fn(e, first.data[i], pool<Rest>().get(e)...);
        }
    }

private:
    template <class T>
    detail::Pool<T>& pool() {
        std::size_t id = detail::typeId<T>();
        if (id >= pools_.size()) pools_.resize(id + 1);
        if (!pools_[id]) pools_[id] = std::make_unique<detail::Pool<T>>();
        return static_cast<detail::Pool<T>&>(*pools_[id]);
    }
    template <class T>
    const detail::Pool<T>* poolPtr() const {
        std::size_t id = detail::typeId<T>();
        if (id >= pools_.size() || !pools_[id]) return nullptr;
        return static_cast<const detail::Pool<T>*>(pools_[id].get());
    }

    std::vector<std::unique_ptr<detail::IPool>> pools_;
    std::vector<bool> alive_;
    std::vector<Entity> free_;
    std::size_t count_ = 0;
};

} // namespace ke
