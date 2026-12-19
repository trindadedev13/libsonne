#pragma once

#include <EGL/egl.h>

#include "Process.hpp"

namespace Sonne::Hooks
{

/**
 * Applies all the hooks
 *
 * @process: process to apply hooks
 * @logger: current logger instance
 */
bool apply(Process &, ILogger &);

/**
 * Applies UI hooks (Android + EGL)
 *
 * @process: process to apply hooks
 * @logger: current logger instance
 */
bool apply(Process &, ILogger &);

/**
 * Hooks eglSwapBuffers and eglCreateWindowSurface.
 *
 * Reasons:
 *   eglSwapBuffers: Draw the ImGUI Overlay.
 *   eglCreateWindowSurface: Capture ANativeWindow.
 */
bool installEglHooks(Process &, ILogger &);

/**
 * Hooks android::InputConsumer::consume function.
 *
 * Every app event pass by this function, so hooking this
 * makes possible repassing it to ImGUI.
 */
bool installAndroidHooks(Process &, ILogger &);

} // namespace Sonne::Hooks
