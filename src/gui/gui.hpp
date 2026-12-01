#pragma once
#include <memory>
#include <string>
struct GuiOptions {
    std::string file = "rx_live.iq";
    int frames = 0;
    std::string screenshot;
};
class Dashboard {
public:
    explicit Dashboard(const GuiOptions& options);
    ~Dashboard();
    void draw();
    void shutdown();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
void setup_gui_style(float scale);
int run_native_gui(const GuiOptions& options);
