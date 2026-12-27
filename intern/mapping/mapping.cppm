export module blur.mapping;

import std.compat;

export namespace blur::mapping {
class File {
  public:
    [[nodiscard]] static std::expected<File, std::error_code> Create(size_t size) noexcept;

    File() noexcept = default;

    // NOLINTBEGIN(readability-redundant-inline-specifier)
    [[nodiscard]] inline std::byte* data() noexcept { return data_.get(); }
    [[nodiscard]] inline size_t size() const noexcept { return data_ != nullptr ? size_ : 0uz; }
    // NOLINTEND(readability-redundant-inline-specifier)

    template <typename Fn>
        requires requires(const Fn& fn) {
            { fn() } noexcept -> std::same_as<void>;
            { std::addressof(fn) } -> std::convertible_to<const void*>;
        }
    [[nodiscard]] std::error_code Access(const Fn& fn) const noexcept {
        if (!TryInvoke(std::addressof(fn), [](const void* const arg) noexcept { (*static_cast<const Fn*>(arg))(); })) {
            return std::make_error_code(std::errc::io_error);
        }

        return {};
    }

  private:
    using Operation = void (*)(const void*) noexcept;

    class Unmap {
      public:
        void operator()(std::byte* data) const noexcept;
    };

    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    inline File(std::byte* data, const size_t size) noexcept : data_(data), size_(size) {}

    [[nodiscard]] bool TryInvoke(const void* arg, Operation op) const noexcept;

    std::unique_ptr<std::byte, Unmap> data_;
    size_t size_ = 0uz;
};
}  // namespace blur::mapping
