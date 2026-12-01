#include "gui.hpp"
#include "imgui.h"
#include "implot.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#include <cstdio>

int run_native_gui(const GuiOptions& options) {
    glfwSetErrorCallback([](int code,const char* message){std::fprintf(stderr,"GLFW %d: %s\n",code,message);});
    if(!glfwInit())return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window=glfwCreateWindow(1440,900,"Pluto — raw I/Q",nullptr,nullptr);
    if(!window){glfwTerminate();return 1;}
    glfwSetWindowSizeLimits(window,1120,740,GLFW_DONT_CARE,GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);glfwSwapInterval(1);
    IMGUI_CHECKVERSION();ImGui::CreateContext();ImPlot::CreateContext();setup_gui_style(1);
    ImGui_ImplGlfw_InitForOpenGL(window,true);ImGui_ImplOpenGL3_Init("#version 330");
    {
        Dashboard dashboard(options);int frames=0;
        while(!glfwWindowShouldClose(window)){
            glfwPollEvents();ImGui_ImplOpenGL3_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();
            dashboard.draw();ImGui::Render();int w,h;glfwGetFramebufferSize(window,&w,&h);
            glViewport(0,0,w,h);glClearColor(0.035f,0.052f,0.078f,1);glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());glfwSwapBuffers(window);
            if(options.frames>0&&++frames>=options.frames)break;
        }
        dashboard.shutdown();
    }
    if(!options.screenshot.empty())std::fprintf(stderr,"--screenshot is supported by the macOS Metal backend only\n");
    ImGui_ImplOpenGL3_Shutdown();ImGui_ImplGlfw_Shutdown();ImPlot::DestroyContext();ImGui::DestroyContext();
    glfwDestroyWindow(window);glfwTerminate();return 0;
}
