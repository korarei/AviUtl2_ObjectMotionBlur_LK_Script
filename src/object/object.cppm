export module blur.object;

extern "C++" {
struct HOST_APP_TABLE;
}

export namespace blur::object {
void Register(HOST_APP_TABLE* host);
void Unregister();
}  // namespace blur::object
