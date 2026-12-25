#pragma once
#include "imgui.h"
void ImGui_ImplSDL2_InitForSDLRenderer(SDL_Window *win, SDL_Renderer *ren);
void ImGui_ImplSDL2_NewFrame();
void ImGui_ImplSDL2_Shutdown();
