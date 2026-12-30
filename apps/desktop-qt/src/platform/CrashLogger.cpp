#include "CrashLogger.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>
#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

QMutex g_logMutex;
QString g_logPath;
QtMessageHandler g_prevHandler = nullptr;

#ifdef Q_OS_WIN
wchar_t g_winLogPath[MAX_PATH] = {0};

void writeRawCrashLog(const char *text) {
    if (g_winLogPath[0] == 0 || !text) return;
    HANDLE h = CreateFileW(
        g_winLogPath,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, text, static_cast<DWORD>(strlen(text)), &written, nullptr);
        CloseHandle(h);
    }
}

LONG WINAPI jotUnhandledExceptionFilter(EXCEPTION_POINTERS *info) {
    if (!info || !info->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    // Ignore non-fatal / debugger / C++ throw exception codes in vectored continue handler
    if (code != EXCEPTION_ACCESS_VIOLATION &&
        code != EXCEPTION_STACK_OVERFLOW &&
        code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_ARRAY_BOUNDS_EXCEEDED &&
        code != STATUS_HEAP_CORRUPTION) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    void *addr = info->ExceptionRecord->ExceptionAddress;

    char modPath[MAX_PATH] = "unknown";
    uintptr_t offset = 0;
    HMODULE hMod = nullptr;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(addr),
            &hMod
        ) && hMod) {
        GetModuleFileNameA(hMod, modPath, MAX_PATH);
        offset = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(hMod);
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[1024];
#ifdef _M_X64
    const unsigned long long rip = info->ContextRecord ? info->ContextRecord->Rip : 0ULL;
    const unsigned long long rsp = info->ContextRecord ? info->ContextRecord->Rsp : 0ULL;
    snprintf(
        buf,
        sizeof(buf),
        "\n[%04u-%02u-%02u %02u:%02u:%02u] FATAL SEH EXCEPTION code=0x%08lX addr=0x%p module=%s+0x%llX RIP=0x%llX RSP=0x%llX\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(code),
        addr,
        modPath,
        static_cast<unsigned long long>(offset),
        rip,
        rsp
    );
#else
    snprintf(
        buf,
        sizeof(buf),
        "\n[%04u-%02u-%02u %02u:%02u:%02u] FATAL SEH EXCEPTION code=0x%08lX addr=0x%p module=%s+0x%llX\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(code),
        addr,
        modPath,
        static_cast<unsigned long long>(offset)
    );
#endif
    writeRawCrashLog(buf);
    return EXCEPTION_CONTINUE_SEARCH;
}
#else
char g_posixLogPath[1024] = {0};

void jotPosixSignalHandler(int sig) {
    if (g_posixLogPath[0] != '\0') {
        const int fd = ::open(g_posixLogPath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            char buf[128];
            const int n = snprintf(buf, sizeof(buf), "\n[SIGNAL] Fatal signal %d caught\n", sig);
            if (n > 0) {
                (void)::write(fd, buf, static_cast<size_t>(n));
            }
            ::close(fd);
        }
    }
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
#endif

void appendQtLogLine(const QString &level, const QString &msg, const QMessageLogContext &ctx) {
    QMutexLocker lock(&g_logMutex);
    if (g_logPath.isEmpty()) return;
    QFile f(g_logPath);
    if (f.size() > 2 * 1024 * 1024) {
        const QString oldPath = g_logPath + QStringLiteral(".old");
        QFile::remove(oldPath);
        QFile::rename(g_logPath, oldPath);
    }
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&f);
        out << QLatin1Char('[') << QDateTime::currentDateTime().toString(Qt::ISODate)
            << QStringLiteral("] [") << level << QStringLiteral("] ") << msg;
        if (ctx.file && ctx.line > 0) {
            out << QStringLiteral(" (") << QString::fromUtf8(ctx.file) << QLatin1Char(':') << ctx.line << QLatin1Char(')');
        }
        out << QLatin1Char('\n');
    }
}

void jotQtMessageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
    if (type == QtCriticalMsg || type == QtFatalMsg) {
        appendQtLogLine(type == QtFatalMsg ? QStringLiteral("FATAL") : QStringLiteral("CRITICAL"), msg, ctx);
    }
    if (g_prevHandler) {
        g_prevHandler(type, ctx, msg);
    }
}

} // namespace

namespace CrashLogger {

void install(const QString &dataDir) {
    QDir().mkpath(dataDir);
    {
        QMutexLocker lock(&g_logMutex);
        g_logPath = QDir(dataDir).filePath(QStringLiteral("crash.log"));
    }

#ifdef Q_OS_WIN
    const std::wstring wpath = QDir::toNativeSeparators(g_logPath).toStdWString();
    if (wpath.size() < MAX_PATH) {
        wcsncpy_s(g_winLogPath, MAX_PATH, wpath.c_str(), _TRUNCATE);
    }
    SetUnhandledExceptionFilter(jotUnhandledExceptionFilter);
    AddVectoredContinueHandler(1, jotUnhandledExceptionFilter);
#else
    const QByteArray u8 = g_logPath.toUtf8();
    if (u8.size() < static_cast<qsizetype>(sizeof(g_posixLogPath))) {
        snprintf(g_posixLogPath, sizeof(g_posixLogPath), "%s", u8.constData());
    }
    std::signal(SIGSEGV, jotPosixSignalHandler);
    std::signal(SIGABRT, jotPosixSignalHandler);
    std::signal(SIGFPE, jotPosixSignalHandler);
#endif

    g_prevHandler = qInstallMessageHandler(jotQtMessageHandler);
}

QString logFilePath() {
    QMutexLocker lock(&g_logMutex);
    return g_logPath;
}

} // namespace CrashLogger
