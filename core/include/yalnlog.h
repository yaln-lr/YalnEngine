#ifndef YALN_LOG_H
#define YALN_LOG_H

// ============================================================================
//  YalnLog —— core 的单一日志出口
//
//  设计目标：库代码不再直接写死 std::cerr / std::cout。
//  默认行为与重构前完全一致（错误→stderr，提示→stdout），
//  应用层可在初始化时重定向到自己的 sink（Qt 状态栏 / 文件 / UI 回调）。
//
//  重定向必须在产生日志的线程使用前设置；sink 指针本身不接管所有权。
// ============================================================================

#include <iostream>
#include <ostream>

#include "global_type.h"

class YALN_CORE_EXPORT YalnLog
{
public:
    static std::ostream& error() { return *m_error; }
    static std::ostream& info()  { return *m_info; }

    // 传入 nullptr 可静默对应级别；默认恢复标准流。
    static void setErrorSink(std::ostream* sink)
    {
        m_error = sink != nullptr ? sink : &nullStream();
    }
    static void setInfoSink(std::ostream* sink)
    {
        m_info = sink != nullptr ? sink : &nullStream();
    }

    static void reset()
    {
        m_error = &std::cerr;
        m_info  = &std::cout;
    }

private:
    static std::ostream& nullStream()
    {
        static struct NullBuf : std::streambuf
        {
            int overflow(int ch) override { return ch; }
        } buf;
        static std::ostream stream(&buf);
        return stream;
    }

    inline static std::ostream* m_error = &std::cerr;
    inline static std::ostream* m_info  = &std::cout;
};

#endif // YALN_LOG_H
