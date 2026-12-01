#include "gui.hpp"
#include "iq_feed.hpp"
#include "imgui.h"
#include "implot.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>

namespace {
const ImVec4 blue(0.18f,0.52f,1,1),red(1,0.32f,0.34f,1),green(0.20f,0.78f,0.42f,1),grey(0.57f,0.61f,0.68f,1);

}
void setup_gui_style(float scale) {
    auto& io=ImGui::GetIO();io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;io.IniFilename=nullptr;
    const char* paths[]={"/System/Library/Fonts/Supplemental/Arial.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf","C:/Windows/Fonts/arial.ttf"};
    static const ImWchar ranges[]={0x20,0xff,0x400,0x52f,0x2000,0x206f,0x2190,0x2194,0};
    bool loaded=false;
    for(auto* path:paths)if(std::filesystem::exists(path)){io.Fonts->AddFontFromFileTTF(path,16*scale,nullptr,ranges);io.FontGlobalScale=1/scale;loaded=true;break;}
    if(!loaded)io.Fonts->AddFontDefault();
    ImGui::StyleColorsDark();auto& style=ImGui::GetStyle();
    style.WindowPadding=ImVec2(16,14);style.FramePadding=ImVec2(8,6);style.ItemSpacing=ImVec2(9,8);
    style.WindowRounding=0;style.FrameRounding=4;style.ChildRounding=4;style.WindowBorderSize=0;
    style.Colors[ImGuiCol_WindowBg]=ImVec4(0.075f,0.085f,0.10f,1);
    ImPlot::StyleColorsDark();auto& ps=ImPlot::GetStyle();ps.PlotPadding=ImVec2(12,10);
    ps.Colors[ImPlotCol_PlotBg]=ImVec4(0.045f,0.055f,0.07f,1);
}

struct Dashboard::Impl {
    IQSubscriber feed;
    std::string path;
    bool magnitude=true,auto_scale=true;
    int shown=512;
    std::shared_ptr<const IQFrame> displayed;
    std::vector<float> scope_i,scope_q,scope_mag,cloud_i,cloud_q;
    double amplitude=100,cloud_amplitude=100;
    explicit Impl(const GuiOptions& options):feed(options.file),path(std::filesystem::absolute(options.file).string()){}
    void refresh_frame() {
        feed.poll();auto latest=feed.frame();
        if(!latest){displayed.reset();scope_i.clear();scope_q.clear();scope_mag.clear();cloud_i.clear();cloud_q.clear();return;}
        if(latest==displayed)return;
        displayed=std::move(latest);
        const auto n=std::min<std::size_t>(shown,displayed->i.size());
        const auto first=displayed->i.size()-n;
        scope_i.assign(displayed->i.begin()+static_cast<std::ptrdiff_t>(first),displayed->i.end());
        scope_q.assign(displayed->q.begin()+static_cast<std::ptrdiff_t>(first),displayed->q.end());
        scope_mag.assign(displayed->magnitude.begin()+static_cast<std::ptrdiff_t>(first),displayed->magnitude.end());
        cloud_i.clear();cloud_q.clear();
        const auto count=std::min<std::size_t>(4096,displayed->i.size());
        cloud_i.reserve(count);cloud_q.reserve(count);
        for(std::size_t k=0;k<count;++k){const auto j=k*displayed->i.size()/count;cloud_i.push_back(displayed->i[j]);cloud_q.push_back(displayed->q[j]);}
        double peak=1,cloud_peak=1;
        for(std::size_t k=0;k<scope_i.size();++k)peak=std::max(peak,double(magnitude?scope_mag[k]:std::max(std::abs(scope_i[k]),std::abs(scope_q[k]))));
        for(std::size_t k=0;k<cloud_i.size();++k)cloud_peak=std::max(cloud_peak,double(std::max(std::abs(cloud_i[k]),std::abs(cloud_q[k]))));
        amplitude=std::max(peak*1.15,amplitude*0.92);cloud_amplitude=std::max(cloud_peak*1.2,cloud_amplitude*0.92);
    }
    void controls() {
        ImGui::TextUnformatted("RX · после свёртки");
        ImGui::SameLine(280);ImGui::TextColored(feed.state()==FeedState::Live?green:grey,"%s",feed.message().c_str());
        ImGui::TextColored(grey,"Источник: %s",path.c_str());
        if(displayed&&displayed->filter_length>1)
            ImGui::TextColored(grey,"Согласованный фильтр: %u единиц · сумма без нормировки · до символьной синхронизации",displayed->filter_length);
        else if(displayed)ImGui::TextColored(grey,"Входной поток без свёртки. Перезапустите RX новой сборкой.");
        ImGui::Separator();
    }
    void plots() {
        if(ImGui::Checkbox("Модуль |I+jQ|",&magnitude)){displayed.reset();refresh_frame();}
        ImGui::SameLine();ImGui::Checkbox("Автомасштаб",&auto_scale);
        ImGui::SameLine();ImGui::SetNextItemWidth(190);
        if(ImGui::SliderInt("Отсчётов на осциллограмме",&shown,128,8192)){displayed.reset();refresh_frame();}
        if(!displayed){ImGui::SameLine();ImGui::TextColored(grey,"Нет данных RX");}
        const float height=std::max(200.0f,ImGui::GetContentRegionAvail().y-26);
        if(ImGui::BeginTable("raw_plots",2,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("wave",ImGuiTableColumnFlags_WidthStretch,1.4f);
            ImGui::TableSetupColumn("cloud",ImGuiTableColumnFlags_WidthStretch,1);
            ImGui::TableNextColumn();
            if(ImPlot::BeginPlot("I / Q после свёртки",ImVec2(-1,height))){
                ImPlot::SetupAxes("Номер выходного отсчёта","Амплитуда после СФ (сумма отсчётов АЦП)");
                if(auto_scale){ImPlot::SetupAxisLimits(ImAxis_X1,0,double(shown-1),ImGuiCond_Always);ImPlot::SetupAxisLimits(ImAxis_Y1,-amplitude,amplitude,ImGuiCond_Always);}
                ImPlot::SetNextLineStyle(blue,1.2f);ImPlot::PlotLine("I",scope_i.data(),int(scope_i.size()));
                ImPlot::SetNextLineStyle(red,1.2f);ImPlot::PlotLine("Q",scope_q.data(),int(scope_q.size()));
                if(magnitude){ImPlot::SetNextLineStyle(green,1.2f);ImPlot::PlotLine("|I+jQ|",scope_mag.data(),int(scope_mag.size()));}
                ImPlot::EndPlot();
            }
            ImGui::TableNextColumn();
            if(ImPlot::BeginPlot("Созвездие · после свёртки",ImVec2(-1,height),ImPlotFlags_Equal|ImPlotFlags_NoLegend)){
                ImPlot::SetupAxes("I после СФ","Q после СФ");
                if(auto_scale)ImPlot::SetupAxesLimits(-cloud_amplitude,cloud_amplitude,-cloud_amplitude,cloud_amplitude,ImGuiCond_Always);
                ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle,1.7f,ImVec4(0.27f,0.7f,1,0.5f),0);
                ImPlot::PlotScatter("RX после СФ",cloud_i.data(),cloud_q.data(),int(cloud_i.size()));
                ImPlot::EndPlot();
            }
            ImGui::EndTable();
        }
        if(displayed)ImGui::TextColored(grey,"RX: %llu отсчётов · кадр %.0f мс назад · %.0f FPS",(unsigned long long)displayed->total_samples,
            double(iq_monotonic_ns()-displayed->received_ns)/1e6,ImGui::GetIO().Framerate);
        else ImGui::TextColored(grey,"Запустите ./pluto_sdr rx в другом терминале. Графики появятся автоматически.");
    }
    void draw() {
        refresh_frame();
        const auto* viewport=ImGui::GetMainViewport();ImGui::SetNextWindowPos(viewport->WorkPos);ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("Pluto I/Q",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
        controls();plots();ImGui::End();
    }
};
Dashboard::Dashboard(const GuiOptions& options):impl_(std::make_unique<Impl>(options)){}
Dashboard::~Dashboard()=default;
void Dashboard::draw(){impl_->draw();}
void Dashboard::shutdown(){}
int main(int argc,char** argv){
    GuiOptions options;
    for(int i=1;i<argc;++i){
        const std::string arg=argv[i];
        if(arg=="--file"&&i+1<argc)options.file=argv[++i];
        else if(arg=="--frames"&&i+1<argc)options.frames=std::max(1,std::atoi(argv[++i]));
        else if(arg=="--screenshot"&&i+1<argc)options.screenshot=argv[++i];
        else{std::cout<<"Usage: sdr_gui [--file rx_live.iq] [--frames N] [--screenshot PATH]\nPassive viewer: run pluto_sdr tx / rx separately in terminals.\n";return arg=="--help"?0:1;}
    }
    return run_native_gui(options);
}
