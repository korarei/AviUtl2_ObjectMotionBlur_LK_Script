module blur.object:cache;

import std.compat;

import :storage;
import :sync;

extern "C++" {
struct FILTER_PROC_VIDEO;
}

namespace blur::object::cache {
struct Stencil {
    std::span<const sync::Snapshot> frames;
    size_t curr = 0uz;
};

class Instance {
  public:
    [[nodiscard]] Stencil Update(const FILTER_PROC_VIDEO* ctx);
    [[nodiscard]] size_t EstimateMemory(size_t idx) const noexcept;

  private:
    struct State {
        std::vector<sync::Snapshot> snapshots;
    };

    void Restore(const FILTER_PROC_VIDEO* ctx);

    std::vector<State> states_;
    Storage storage_;
};
}  // namespace blur::object::cache
