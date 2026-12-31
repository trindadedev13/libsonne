#pragma once

#include <EGL/egl.h>
#include <android/input.h>

#include "Logger.hpp"
#include "Process.hpp"

/**
 * What the hooks need from the overlay: see src/VulkUI/Overlay.cpp.
 */
namespace Sonne::Overlay
{

// Called from the EGL swap hook on the GL-owning thread.
void render(Process &, ILogger &, EGLDisplay display, EGLSurface surface);

// Feeds an event to the UI; returns whether it was for the UI, and so not for the game. That is
// the same for all the events of a gesture, from ACTION_DOWN to ACTION_UP.
bool processInputEvent(AInputEvent *event);

} // namespace Sonne::Overlay
