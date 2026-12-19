#pragma once

#include <android/log.h>
#include <fstream>
#include <ios>
#include <mutex>
#include <ostream>
#include <streambuf>
#include <string>
#include <unistd.h>
#include <utility>

#include "Config.hpp"

namespace Sonne
{

struct ILogger
{
    explicit ILogger(std::ostream &os, std::string const &tag, bool print_tag = true)
        : _stream{os},
          _tag{tag},
          _print_tag{print_tag}
    {
    }

    template <typename... Args>
    inline void i(Args &&...args)
    {
        log("I", std::forward<Args>(args)...);
    }

    template <typename... Args>
    inline void e(Args &&...args)
    {
        log("E", std::forward<Args>(args)...);
    }

    template <typename... Args>
    void log(const char *kind, Args &&...args)
    {
        if (!_enable)
            return;

        std::lock_guard<std::mutex> lock{_mtx};
        if (_print_tag)
            _stream << _tag << " (" << kind << "): ";
        (_stream << ... << std::forward<Args>(args));
        _stream << '\n' << std::flush;
    }

    void setEnabled(bool enabled)
    {
        _enable = enabled;
    }

private:
    std::ostream &_stream;
    std::mutex _mtx;
    std::string _tag;
    bool _print_tag;
    bool _enable = true;
};

/**** BEGIN: ANDROID ****/
struct AndroidLogStreamBuf : public std::streambuf
{
    explicit AndroidLogStreamBuf(std::string const &tag, int prio = ANDROID_LOG_INFO)
        : _prio{prio},
          _tag{tag}
    {
    }

    ~AndroidLogStreamBuf() override
    {
        flushLine();
    }

protected:
    int_type overflow(int_type c) override
    {
        if (c == traits_type::eof())
            return traits_type::not_eof(c);
        if (c == '\n')
            flushLine();
        else
            _buf.push_back(static_cast<char>(c));
        return c;
    }

    std::streamsize xsputn(const char *s, std::streamsize n) override
    {
        for (std::streamsize i = 0; i < n; ++i)
            overflow(traits_type::to_int_type(s[i]));
        return n;
    }

private:
    void flushLine()
    {
        if (_buf.empty())
            return;
        __android_log_write(_prio, _tag.c_str(), _buf.c_str());
        _buf.clear();
    }

    int _prio;
    std::string _tag;
    std::string _buf;
};

struct AndroidLogStream : public std::ostream
{
    explicit AndroidLogStream(std::string const &tag, int prio = ANDROID_LOG_INFO)
        : std::ostream{nullptr},
          _buf{tag, prio}
    {
        rdbuf(&_buf);
    }

private:
    AndroidLogStreamBuf _buf;
};

/**** BEGIN: TEE */
struct TeeStreamBuf : public std::streambuf
{
    TeeStreamBuf(std::streambuf *a, std::streambuf *b)
        : _a(a),
          _b(b)
    {
    }

protected:
    int_type overflow(int_type c) override
    {
        if (traits_type::eq_int_type(c, traits_type::eof()))
            return traits_type::not_eof(c);
        char ch = traits_type::to_char_type(c);
        _a->sputc(ch);           // arquivo: ignora falha
        auto cb = _b->sputc(ch); // logcat: decide o resultado
        return traits_type::eq_int_type(cb, traits_type::eof()) ? traits_type::eof() : c;
    }

    std::streamsize xsputn(const char *s, std::streamsize n) override
    {
        _a->sputn(s, n);
        return _b->sputn(s, n);
    }

    int sync() override
    {
        _a->pubsync();
        return _b->pubsync();
    }

private:
    std::streambuf *_a;
    std::streambuf *_b;
};

struct TeeLogStream : public std::ostream
{
    TeeLogStream(std::string const &path, std::string const &tag, int prio = ANDROID_LOG_INFO)
        : std::ostream(nullptr),
          _path{path},
          _file{path, std::ios::out | std::ios::app},
          _android{tag, prio},
          _tee{_file.rdbuf(), &_android}
    {
        rdbuf(&_tee);
    }

    bool inline fileOpen(void) const
    {
        return _file.is_open();
    }

    bool clearFile(void)
    {
        if (!fileOpen())
            return false;
        _file.flush();
        return truncate(_path.c_str(), 0) == 0;
    }

private:
    std::string _path;
    std::ofstream _file;
    AndroidLogStreamBuf _android;
    TeeStreamBuf _tee;
};

// The app instance of logger
// only use it where you can't pass Logger through arguments
// otherwise use arguments
static ILogger &getGlobalLogger(void)
{
    static TeeLogStream teeLogStream{"/data/local/tmp/" + Config::targetName + ".log", Config::targetName};
    static ILogger logger{teeLogStream, Config::targetName, true};
    return logger;
}

} // namespace Sonne
