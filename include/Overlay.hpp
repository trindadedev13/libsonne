#pragma once

#include <EGL/egl.h>
#include <android/input.h>
#include <android/native_window.h>

#include "Logger.hpp"
#include "Process.hpp"

/**
 * What the hooks need from the overlay. SONNE_UI, in CMake, chooses who implements it:
 *   vulkui: src/VulkUI/Overlay.cpp
 *   imgui:  src/ImGuiOverlay.cpp
 */
namespace Sonne::Overlay
{

// Called when EGL creates a window surface.
void setWindow(ANativeWindow *window);

// Called from the EGL swap hook on the GL-owning thread.
void render(Process &, ILogger &, EGLDisplay display, EGLSurface surface);

// Feeds an event to the UI; returns whether it was for the UI, and so not for the game. That is
// the same for all the events of a gesture, from ACTION_DOWN to ACTION_UP.
bool processInputEvent(AInputEvent *event);

} // namespace Sonne::Overlay
