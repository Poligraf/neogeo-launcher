#pragma once
#include "imgui.h"
void ImGui_ImplSDLRenderer2_Init(SDL_Renderer *ren);
void ImGui_ImplSDLRenderer2_NewFrame();
void ImGui_ImplSDLRenderer2_RenderDrawData(ImDrawData *data, SDL_Renderer *ren);
void ImGui_ImplSDLRenderer2_Shutdown();
