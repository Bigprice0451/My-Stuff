// Intentionally compiled for x86_64-pc-windows-msvc without a CRT. Its point
// layout and constructors match ImVec2 from our pinned ImGui header.
extern "C" { int _fltused = 0; } // MSVC floating-point link marker; no CRT code is needed.
struct Point
{
    float x, y;
    Point() : x(0), y(0) {}
    Point(float x_value, float y_value) : x(x_value), y(y_value) {}
};
static float position_x = -123.5f, position_y = 456.25f;
// C linkage only keeps GetProcAddress names stable; the non-POD C++ return
// convention is the specific behavior this cross-compiler fixture tests.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreturn-type-c-linkage"
extern "C" __declspec(dllexport) Point fixture_position()
{ return {position_x, position_y}; }
extern "C" __declspec(dllexport) Point fixture_size()
{ return {1920.0f, 1080.0f}; }
#pragma clang diagnostic pop
extern "C" __declspec(dllexport) void fixture_set(float x, float y)
{ position_x = x; position_y = y; }
