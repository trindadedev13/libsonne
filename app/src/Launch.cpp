#include "Launch.hpp"

#include <android/native_activity.h>
#include <jni.h>

namespace Sonne
{

namespace
{

// True if a method of Java threw something.
bool failed(JNIEnv *env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

bool start(JNIEnv *env, jobject activity, char const *package)
{
    auto const context = env->FindClass("android/content/Context");
    auto const manager = env->CallObjectMethod(
        activity,
        env->GetMethodID(context, "getPackageManager", "()Landroid/content/pm/PackageManager;"));
    if (failed(env) || !manager)
        return false;
    auto const intent = env->CallObjectMethod(
        manager,
        env->GetMethodID(env->FindClass("android/content/pm/PackageManager"),
                         "getLaunchIntentForPackage",
                         "(Ljava/lang/String;)Landroid/content/Intent;"),
        env->NewStringUTF(package));
    if (failed(env) || !intent)
        return false;
    env->CallVoidMethod(activity,
                        env->GetMethodID(context, "startActivity", "(Landroid/content/Intent;)V"),
                        intent);
    return !failed(env);
}

} // namespace

bool launchApp(ANativeActivity *activity, std::string const &process)
{
    // the other processes of an app are called package:name
    auto const package = process.substr(0, process.find(':'));
    JNIEnv *env = nullptr;
    // VulkUI already attached this thread
    if (!activity || activity->vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK)
        return false;
    if (env->PushLocalFrame(16) != 0)
    {
        failed(env);
        return false;
    }
    bool const started = start(env, activity->clazz, package.c_str());
    env->PopLocalFrame(nullptr);
    return started;
}

} // namespace Sonne
