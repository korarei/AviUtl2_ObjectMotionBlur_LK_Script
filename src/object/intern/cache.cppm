module blur.object:cache;

import std.compat;

import :storage;
import :sync;

extern "C++" {
struct FILTER_PROC_VIDEO;
}

namespace blur::object::cache {
enum class Error : uint8_t {
    kTooFewFrames = 1,
    kInvalidCount,
    kInvalidIndex,
    kObjectIdConflict,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

struct Stencil {
    std::span<const sync::Snapshot> frames;
    size_t curr = 0uz;
};

class Instance {
  public:
    [[nodiscard]] std::expected<Stencil, std::error_code> Update(const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] size_t EstimateMemory(size_t idx) const noexcept;

  private:
    struct Layout {
        size_t count;
        size_t idx;
        size_t len;
    };

    struct Identity {
        int64_t frame;
        int64_t id;
    };

    struct State {
        std::vector<sync::Snapshot> snapshots;
        std::optional<Identity> last;
    };

    [[nodiscard]] static std::expected<Layout, std::error_code> Validate(const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Init(const Layout& layout, const FILTER_PROC_VIDEO* ctx) noexcept;
    void Persist(size_t idx, const sync::Snapshot& snapshot, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Restore(const Layout& layout) noexcept;

    std::vector<State> states_;
    storage::Store storage_;
};
}  // namespace blur::object::cache

template <>
struct std::is_error_code_enum<blur::object::cache::Error> : std::true_type {};
