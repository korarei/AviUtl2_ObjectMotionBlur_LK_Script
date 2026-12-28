module blur.object:renderer;

import std.compat;

import :types;

extern "C++" {
struct ID3D11Texture2D;
}

namespace blur::object::renderer {
template <typename T = int>
    requires std::same_as<T, int> || std::same_as<T, unsigned int> || std::same_as<T, float> || std::same_as<T, double>
inline constexpr T kMaxExtent = static_cast<T>(16384);

struct Target {
    ID3D11Texture2D* tex = nullptr;
    float w = 0.0f;
    float h = 0.0f;
};

struct Input {
    ID3D11Texture2D* img = nullptr;
    ID3D11Texture2D* map = nullptr;
};

struct alignas(16) Param {
    float origin[2] = {0.0f, 0.0f};
    float texel[2] = {1.0f, 1.0f};
    float mix[2] = {0.0f, 1.0f};
    float falloff[2] = {0.0f, 0.0f};
    int32_t samples = 1;
    float map_inset = 0.0f;
    float alpha_mode = 0.0f;
    float seed = 0.0f;
};

class Pass {
  public:
    template <typename Fn>
        requires std::is_nothrow_invocable_v<Fn&, std::span<Float2x3>> &&
                 std::same_as<std::invoke_result_t<Fn&, std::span<Float2x3>>, void>
    [[nodiscard]] static std::error_code operator()(const Target& target, const Input& input, const Param& param,
                                                    Fn&& sample) {
        if (const auto ec = Update(target.tex)) {
            return ec;
        }

        {
            auto mapping = Map(param.samples);
            if (!mapping) {
                return mapping.error();
            }

            std::invoke(sample, mapping->data());
        }

        return Draw(target, input, param);
    }

  private:
    class Mapping {
      public:
        explicit Mapping(std::span<Float2x3> data) noexcept : data_(data) {}

        Mapping(const Mapping&) = delete;
        Mapping& operator=(const Mapping&) = delete;

        Mapping(Mapping&& other) noexcept : data_(std::exchange(other.data_, {})) {}
        Mapping& operator=(Mapping&&) = delete;

        ~Mapping();

        [[nodiscard]] std::span<Float2x3> data() const noexcept { return data_; }

      private:
        std::span<Float2x3> data_;
    };

    [[nodiscard]] static std::error_code Update(ID3D11Texture2D* tex);
    [[nodiscard]] static std::expected<Mapping, std::error_code> Map(int samples);
    [[nodiscard]] static std::error_code Draw(const Target& target, const Input& input, const Param& param);
};

inline constexpr Pass Render{};

void Reset();
}  // namespace blur::object::renderer
