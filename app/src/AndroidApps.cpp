#include "AndroidApps.hpp"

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

// For a thread that Java may not know, and for what it creates until the end of the block.
class Java
{
public:
    explicit Java(JavaVM *vm)
        : _vm{vm}
    {
        auto const found = vm->GetEnv(reinterpret_cast<void **>(&_env), JNI_VERSION_1_6);
        if (found == JNI_EDETACHED)
        {
            _attached = vm->AttachCurrentThread(&_env, nullptr) == JNI_OK;
            if (!_attached)
                _env = nullptr;
        }
        else if (found != JNI_OK)
        {
            _env = nullptr;
        }
        if (_env && _env->PushLocalFrame(32) != 0)
        {
            failed(_env);
            _ready = false;
        }
    }
    ~Java()
    {
        if (_env && _ready)
            _env->PopLocalFrame(nullptr);
        if (_attached)
            _vm->DetachCurrentThread();
    }
    Java(Java const &) = delete;
    Java &operator=(Java const &) = delete;

    // null if nothing can be done
    JNIEnv *env() const
    {
        return _ready ? _env : nullptr;
    }

private:
    JavaVM *_vm;
    JNIEnv *_env = nullptr;
    bool _attached = false, _ready = true;
};

// null if it throws, as when there is no such app
template <typename... Args>
jobject call(JNIEnv *env, jobject object, char const *type, char const *name, char const *signature, Args... args)
{
    // the class that is documented: the one of the object may be hidden from the apps
    auto const method = env->GetMethodID(env->FindClass(type), name, signature);
    if (failed(env))
        return nullptr;
    auto const result = env->CallObjectMethod(object, method, args...);
    return failed(env) ? nullptr : result;
}

jobject launchIntent(JNIEnv *env, jobject manager, std::string const &package)
{
    return call(env, manager, "android/content/pm/PackageManager", "getLaunchIntentForPackage", "(Ljava/lang/String;)Landroid/content/Intent;", env->NewStringUTF(package.c_str()));
}

jobject applicationInfo(JNIEnv *env, jobject manager, std::string const &package)
{
    return call(env, manager, "android/content/pm/PackageManager", "getApplicationInfo", "(Ljava/lang/String;I)Landroid/content/pm/ApplicationInfo;", env->NewStringUTF(package.c_str()), jint{0});
}

// As UTF-8: the one of JNI has the emojis in another way.
std::string textOf(JNIEnv *env, jobject chars)
{
    auto const text = call(env, chars, "java/lang/Object", "toString", "()Ljava/lang/String;");
    if (!text)
        return {};
    auto const bytes = static_cast<jbyteArray>(call(env, text, "java/lang/String", "getBytes", "(Ljava/lang/String;)[B", env->NewStringUTF("UTF-8")));
    if (!bytes)
        return {};
    std::string out(static_cast<std::size_t>(env->GetArrayLength(bytes)), '\0');
    env->GetByteArrayRegion(bytes, 0, static_cast<jsize>(out.size()), reinterpret_cast<jbyte *>(out.data()));
    // it is for a single line
    for (auto &c : out)
        if (static_cast<unsigned char>(c) < ' ')
            c = ' ';
    return out;
}

bool isGame(JNIEnv *env, jobject info)
{
    constexpr jint CategoryGame = 0, FlagIsGame = 1 << 25; // the flag is the old way
    auto const type = env->GetObjectClass(info);
    return env->GetIntField(info, env->GetFieldID(type, "category", "I")) == CategoryGame ||
           env->GetIntField(info, env->GetFieldID(type, "flags", "I")) & FlagIsGame;
}

} // namespace

bool launchApp(ANativeActivity *activity, std::string const &process)
{
    if (!activity)
        return false;
    Java const java{activity->vm};
    auto *env = java.env();
    if (!env)
        return false;
    auto const manager = call(env, activity->clazz, "android/content/Context", "getPackageManager", "()Landroid/content/pm/PackageManager;");
    auto const intent = manager ? launchIntent(env, manager, packageOf(process)) : nullptr;
    if (!intent)
        return false;
    env->CallVoidMethod(activity->clazz,
                        env->GetMethodID(env->FindClass("android/content/Context"), "startActivity", "(Landroid/content/Intent;)V"),
                        intent);
    return !failed(env);
}

AndroidApps::AndroidApps(ANativeActivity const *activity)
{
    if (!activity)
        return;
    _vm = activity->vm;
    Java const java{_vm};
    auto *env = java.env();
    if (!env)
        return;
    // not of the activity: that would keep it after its end
    auto const context = call(env, activity->clazz, "android/content/Context", "getApplicationContext", "()Landroid/content/Context;");
    auto const manager = context ? call(env, context, "android/content/Context", "getPackageManager", "()Landroid/content/pm/PackageManager;") : nullptr;
    if (manager)
        _manager = env->NewGlobalRef(manager);
}

AppInfo AndroidApps::info(std::string const &package)
{
    if (!_manager)
        return {};
    Java const java{_vm};
    auto *env = java.env();
    auto const found = env ? applicationInfo(env, _manager, package) : nullptr;
    if (!found)
        return {};
    auto const label = call(env, _manager, "android/content/pm/PackageManager", "getApplicationLabel", "(Landroid/content/pm/ApplicationInfo;)Ljava/lang/CharSequence;", found);

    AppInfo info;
    if (label)
        info.label = textOf(env, label);
    if (launchIntent(env, _manager, package))
        info.kind = isGame(env, found) ? AppInfo::Kind::Game : AppInfo::Kind::App;
    return info;
}

std::vector<std::uint8_t> AndroidApps::icon(std::string const &package)
{
    constexpr auto Size = static_cast<jint>(IconSize);
    if (!_manager)
        return {};
    Java const java{_vm};
    auto *env = java.env();
    if (!env)
        return {};
    auto const drawable = call(env, _manager, "android/content/pm/PackageManager", "getApplicationIcon", "(Ljava/lang/String;)Landroid/graphics/drawable/Drawable;", env->NewStringUTF(package.c_str()));
    if (!drawable)
        return {};

    auto const configType = env->FindClass("android/graphics/Bitmap$Config");
    auto const config = env->GetStaticObjectField(
        configType,
        env->GetStaticFieldID(configType, "ARGB_8888", "Landroid/graphics/Bitmap$Config;"));
    auto const bitmapType = env->FindClass("android/graphics/Bitmap");
    auto const bitmap = env->CallStaticObjectMethod(
        bitmapType,
        env->GetStaticMethodID(bitmapType, "createBitmap", "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;"),
        Size,
        Size,
        config);
    if (failed(env) || !bitmap)
        return {};
    auto const canvasType = env->FindClass("android/graphics/Canvas");
    auto const canvas = env->NewObject(canvasType, env->GetMethodID(canvasType, "<init>", "(Landroid/graphics/Bitmap;)V"), bitmap);
    if (failed(env) || !canvas)
        return {};

    auto const drawableType = env->FindClass("android/graphics/drawable/Drawable");
    env->CallVoidMethod(drawable, env->GetMethodID(drawableType, "setBounds", "(IIII)V"), jint{0}, jint{0}, Size, Size);
    if (failed(env))
        return {};
    env->CallVoidMethod(drawable, env->GetMethodID(drawableType, "draw", "(Landroid/graphics/Canvas;)V"), canvas);
    if (failed(env))
        return {};

    std::vector<jint> colors(IconSize * IconSize); // alpha, red, green and blue
    auto const array = env->NewIntArray(static_cast<jsize>(colors.size()));
    if (failed(env) || !array)
        return {};
    env->CallVoidMethod(bitmap, env->GetMethodID(bitmapType, "getPixels", "([IIIIIII)V"), array, jint{0}, Size, jint{0}, jint{0}, Size, Size);
    if (failed(env))
        return {};
    env->GetIntArrayRegion(array, 0, static_cast<jsize>(colors.size()), colors.data());

    std::vector<std::uint8_t> pixels;
    pixels.reserve(colors.size() * 4);
    for (auto const signedColor : colors)
    {
        auto const color = static_cast<std::uint32_t>(signedColor);
        for (int const shift : {16, 8, 0, 24})
            pixels.push_back(static_cast<std::uint8_t>(color >> shift));
    }
    return pixels;
}

} // namespace Sonne
