module blur.object:cache;

import std.compat;

import :frame;
import :storage;

extern "C++" {
struct FILTER_PROC_VIDEO;
}

namespace blur::object::cache {
enum class Error : uint8_t {
    kTooFewFrames = 1u,
    kInvalidCount,
    kInvalidIndex,
    kObjectIdConflict,
    kLengthMismatch,
    kSnapshotUnavailable,
};

class Instance {
  public:
    [[nodiscard]] std::expected<frame::Stencil, std::error_code> Update(const FILTER_PROC_VIDEO* ctx) noexcept;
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

    class Collection {
      public:
        struct State {
            State() noexcept = default;
            State(const State&) = delete;
            State& operator=(const State&) = delete;
            State(State&&) noexcept = default;
            State& operator=(State&&) noexcept = default;
            ~State() noexcept = default;

            std::vector<frame::Snapshot> snapshots;
            std::optional<Identity> last;
        };

        Collection() noexcept = default;
        Collection(const Collection&) = delete;
        Collection& operator=(const Collection&) = delete;
        Collection(Collection&&) noexcept = default;
        Collection& operator=(Collection&&) noexcept = default;
        ~Collection() noexcept = default;

        [[nodiscard]] std::error_code Init(const Layout& layout) noexcept;

        [[nodiscard]] size_t len() const noexcept { return len_; }
        [[nodiscard]] size_t size() const noexcept { return states_.size(); }
        [[nodiscard]] State& state(const size_t idx) noexcept { return states_[idx]; }
        [[nodiscard]] const State& state(const size_t idx) const noexcept { return states_[idx]; }

        void Clear() noexcept {
            states_.clear();
            len_ = 1uz;
        }

      private:
        size_t len_ = 0uz;
        std::vector<State> states_;
    };

    [[nodiscard]] static std::expected<Layout, std::error_code> Validate(const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Init(const Layout& layout, const FILTER_PROC_VIDEO* ctx) noexcept;
    void Persist(size_t idx, const frame::Snapshot& snapshot, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Restore(const Layout& layout) noexcept;

    Collection collection_;
    storage::Store storage_;
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;
}  // namespace blur::object::cache

template <>
struct std::is_error_code_enum<blur::object::cache::Error> : std::true_type {};
