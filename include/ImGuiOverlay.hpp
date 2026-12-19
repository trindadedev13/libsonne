#pragma once

#include <EGL/egl.h>
#include <android/input.h>
#include <android/native_window.h>

#include "Process.hpp"
#include "Logger.hpp"

namespace Sonne
{

// Called when EGL creates a window surface; retained for the official ImGui Android backend.
void setImGuiAndroidWindow(ANativeWindow *window);

// Called from the EGL swap hook on the GL-owning thread.
void renderImGuiOverlay(Process &, ILogger &, EGLDisplay display, EGLSurface surface);

// Feeds events to ImGui_ImplAndroid_HandleInputEvent; returns whether a motion event hits the UI.
int processImGuiAndroidInputEvent(AInputEvent *event);

} // namespace Sonne
