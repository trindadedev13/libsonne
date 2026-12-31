#pragma once

#include <android/input.h>

namespace Sonne
{

/**
 * Changes the action of a motion event in place, for who gets it next.
 *
 * The NDK can only read it, and where it is inside of android::MotionEvent depends on the version
 * and on the vendor. So the first time it looks for the field: the one that changes what
 * AMotionEvent_getAction() says.
 *
 * Returns false, with the event as it was, if there is no such field.
 */
bool setMotionAction(AInputEvent *event, int32_t action);

} // namespace Sonne
