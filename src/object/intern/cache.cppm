module blur.object:cache;

import std.compat;

import blur.aviutl;
import blur.mapping;

import :frame;
import :storage;

namespace blur::object::cache {
enum class Error : uint8_t {
    kTooFewFrames = 1u,
    kUnknownObjectCount,
    kInvalidObjectCount,
    kObjectCountConflict,
    kObjectIdConflict,
    kInvalidObjectIndex,
    kFrameCountMismatch,
    kSnapshotUnavailable,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

struct Usage {
    size_t metadata;
    size_t mapped;
};

class Instance {
  public:
    [[nodiscard]] Usage usage() const noexcept;

    [[nodiscard]] std::expected<frame::Stencil, std::error_code> Update(const FILTER_PROC_VIDEO* ctx) noexcept;

  private:
    struct Layout {
        size_t frames;
        size_t objects;
    };

    struct Identity {
        int64_t epoch;
        int64_t id;
        int32_t frame;
        int32_t objects;
        std::expected<int32_t, Error> next_idx{0};
        bool is_redraw = false;
    };

    class Collection {
      public:
        class Accessor {
          public:
            Accessor(const Accessor&) = delete;
            Accessor& operator=(const Accessor&) = delete;

            Accessor(Accessor&&) = delete;
            Accessor& operator=(Accessor&&) = delete;

            ~Accessor() noexcept = default;

            void Read(size_t frame_idx, frame::Snapshot& dst) const noexcept;

            template <size_t N>
            void Read(const size_t frame_idx, std::array<frame::Snapshot, N>& dst) const noexcept {
                for (size_t i = 0uz; i < N; ++i) {
                    Read(frame_idx + i, dst[i]);
                }
            }

            [[nodiscard]] frame::Snapshot& Slot(size_t frame_idx) const noexcept;

          private:
            friend class Collection;

            Accessor(Collection& collection, const size_t object_idx) noexcept
                : collection_(collection), object_idx_(object_idx) {}

            Collection& collection_;
            size_t object_idx_;
        };

        [[nodiscard]] static std::expected<Collection, std::error_code> Create(const Layout& layout) noexcept;

        // NOLINTBEGIN(readability-redundant-inline-specifier)
        [[nodiscard]] inline size_t frames() const noexcept { return frames_.size(); }
        [[nodiscard]] inline size_t objects() const noexcept { return objects_; }
        // NOLINTEND(readability-redundant-inline-specifier)

        [[nodiscard]] Usage usage() const noexcept;

        [[nodiscard]] bool IsInitialized(size_t frame_idx) const noexcept;
        void Invalidate(size_t frame_idx) noexcept;

        template <typename Fn>
            requires requires(const Fn& fn, const Accessor& access) {
                { fn(access) } noexcept -> std::same_as<void>;
            }
        [[nodiscard]] std::error_code Access(const size_t object_idx, const Fn& fn) noexcept {
            return mapping_.Access([&] noexcept {
                const Accessor access{*this, object_idx};
                fn(access);
            });
        }

      private:
        size_t objects_ = 0uz;
        std::vector<frame::Snapshot*> frames_;
        mapping::File mapping_;
    };

    [[nodiscard]] std::expected<Layout, std::error_code> Validate(int32_t frame, bool is_reference,
                                                                  const FILTER_PROC_VIDEO* ctx) noexcept;
    void Invalidate(int32_t frame, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Init(const Layout& layout, bool is_reference, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Rebuild(const FILTER_PROC_VIDEO* ctx) noexcept;
    void Persist(size_t idx, const frame::Snapshot& snapshot, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Restore(const Layout& layout, double last_time) noexcept;

    Collection collection_;
    std::optional<Identity> identity_;
    storage::Store storage_;
    bool is_cleared_ = false;
    bool should_rebuild_ = false;
};
}  // namespace blur::object::cache

template <>
struct std::is_error_code_enum<blur::object::cache::Error> : std::true_type {};
