// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "openfx/ofxVisibility.h"

#if defined(__APPLE__)
#  include <pthread.h>
#elif defined(__linux__)
#  include <sys/syscall.h>
#  include <unistd.h>
#elif defined(_WIN32)
// Declared here rather than through <windows.h>, which defines far too much
// for a header every plugin includes.
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentThreadId();
#endif

OPENFX_HIDDEN_BEGIN

namespace openfx {

// String formatter: forward decls
template <typename... Args>
std::string format(const std::string& fmt, Args&&... args);

inline void format_impl(std::ostringstream& oss, const char* fmt);

template <typename T, typename... Args>
void format_impl(std::ostringstream& oss, const char* fmt, T&& value, Args&&... args);

/**
 * @brief Simple, customizable logging facility for the OpenFX API wrapper
 *
 * A log call never throws. Any exception from formatting the message or from the
 * handler is swallowed, so logging is safe anywhere, including at a C boundary.
 */
class Logger {
 public:
  /**
   * @brief Log levels
   */
  enum class Level {
    Debug,    ///< Debug messages
    Info,     ///< Informational messages
    Warning,  ///< Warning messages
    Error,    ///< Error messages
    Off       ///< Above every message level; setLevel(Level::Off) silences the log
  };

  /**
   * @brief Log handler function type
   *
   * @param level The log level
   * @param timestamp Timestamp when log was created
   * @param message The log message
   */
  using LogHandler =
      std::function<void(Level level, std::chrono::system_clock::time_point timestamp,
                         const std::string& message)>;

  /**
   * @brief Set a custom log handler
   *
   * @param handler The log handler function
   */
  static void setLogHandler(LogHandler handler);

  /**
   * @brief Append the log to a file instead
   *
   * For a plugin running in a host whose standard output goes nowhere, as it does
   * in most hosts. Each message is written as one line with the local time to the
   * millisecond, the thread and the level. Each line is flushed as it is written,
   * so if the host crashes, the last message is still in the file.
   *
   * @param path The file, created if need be
   * @return Whether the file could be opened. If not, the log output is unchanged.
   */
  static bool logToFile(const std::string& path);

  /**
   * @brief Log at debug level to the file given by an environment variable
   *
   * For debugging a plugin in a host. When @p variable gives a file, the log goes
   * to that file (see logToFile) and the level becomes Debug, so the log shows
   * every action the plugin receives and the status the plugin returns. Otherwise
   * nothing changes.
   *
   * @param variable The environment variable, such as "MYPLUGIN_LOG"
   * @return Whether the log now goes to the file
   */
  static bool logToFileFromEnvironment(const char* variable);

  /**
   * @brief The calling thread's ID, as the system's debugger shows it
   *
   * This is the thread ID shown in lldb's thread list on macOS, the kernel thread
   * ID (gdb's LWP) on Linux, and GetCurrentThreadId() on Windows, so a line in the
   * log can be matched with a thread in the debugger. The default and file handlers
   * put this ID on every line. A custom handler runs on the thread that logged the
   * message, so it can call threadId() too.
   */
  static std::uint64_t threadId() noexcept;

  /**
   * @brief Set a context string (e.g., plugin name) to prepend to all log messages
   *
   * @param context The context string (typically plugin name)
   */
  static void setContext(const std::string& context);

  /**
   * @brief Get the current context string
   *
   * @return The current context string
   */
  static std::string getContext();

  /**
   * @brief Set the minimum log level; messages below this level are dropped
   *
   * @param level The minimum log level
   */
  static void setLevel(Level level) noexcept;

  /**
   * @brief Get the current minimum log level
   *
   * @return The current minimum log level
   */
  static Level getLevel() noexcept;

  /**
   * @brief Log a debug message
   *
   * @param format The message, with a {} placeholder for each of @p args
   * @param args Arguments to format
   */
  template <typename... Args>
  static void debug(std::string_view format, Args&&... args) noexcept {
    log(Level::Debug, format, std::forward<Args>(args)...);
  }

  /**
   * @brief Log an informational message
   *
   * @param format The message, with a {} placeholder for each of @p args
   * @param args Arguments to format
   */
  template <typename... Args>
  static void info(std::string_view format, Args&&... args) noexcept {
    log(Level::Info, format, std::forward<Args>(args)...);
  }

  /**
   * @brief Log a warning message
   *
   * @param format The message, with a {} placeholder for each of @p args
   * @param args Arguments to format
   */
  template <typename... Args>
  static void warn(std::string_view format, Args&&... args) noexcept {
    log(Level::Warning, format, std::forward<Args>(args)...);
  }

  /**
   * @brief Log an error message
   *
   * @param format The message, with a {} placeholder for each of @p args
   * @param args Arguments to format
   */
  template <typename... Args>
  static void error(std::string_view format, Args&&... args) noexcept {
    log(Level::Error, format, std::forward<Args>(args)...);
  }

 private:
  /**
   * @brief Log a message with the specified level
   *
   * A message below the current level is dropped before it is formatted.
   *
   * @param level The log level
   * @param format The message, with a {} placeholder for each of @p args
   * @param args Arguments to format
   */
  template <typename... Args>
  static void log(Level level, std::string_view format, Args&&... args) noexcept {
    if (level < getLevel())
      return;
    try {
      const auto timestamp = std::chrono::system_clock::now();
      emit(level, timestamp, format_message(format, std::forward<Args>(args)...));
    } catch (...) {  // NOLINT(bugprone-empty-catch): a log call never throws
    }
  }

  /**
   * @brief Pass a formatted message, prefixed by the context, to the handler
   */
  static void emit(Level level, std::chrono::system_clock::time_point timestamp,
                   const std::string& message);

  /**
   * @brief Default log handler implementation
   *
   * @param level The log level
   * @param timestamp Timestamp when log was created
   * @param message The message to log
   */
  static void defaultLogHandler(Level level,
                                std::chrono::system_clock::time_point timestamp,
                                const std::string& message);

  static std::tm localTime(std::chrono::system_clock::time_point timestamp);

  // threadId() formatted as the system's debugger shows it: in hex on macOS, as
  // lldb does, and in decimal elsewhere.
  static std::string threadLabel();

  /**
   * @brief Format a message using the simple formatter
   *
   * @param format Format string with {} placeholders
   * @param args Arguments to format
   * @return Formatted string
   */
  template <typename... Args>
  static std::string format_message(std::string_view format, Args&&... args) {
    if constexpr (sizeof...(args) == 0) {
      return std::string(format);
    } else {
      return ::openfx::format(std::string(format), std::forward<Args>(args)...);
    }
  }

  // Static member variables (inline in C++17)
  static inline LogHandler g_logHandler = defaultLogHandler;
  static inline std::mutex g_logMutex;
  static inline std::string g_context;
  static inline std::atomic<Level> g_logLevel{Level::Info};
};

// Inline implementations for non-template methods

inline void Logger::setLogHandler(LogHandler handler) {
  if (handler) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logHandler = std::move(handler);
  } else {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logHandler = defaultLogHandler;
  }
}

inline bool Logger::logToFile(const std::string& path) {
  struct File {
    std::mutex mutex;
    std::ofstream out;
  };
  auto file = std::make_shared<File>();
  file->out.open(path, std::ios::app);
  if (!file->out)
    return false;
  setLogHandler([file](Level level, std::chrono::system_clock::time_point timestamp,
                       const std::string& message) {
    static constexpr const char* kNames[] = {"debug", "info", "warning", "error", "off"};
    const std::tm local = localTime(timestamp);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        timestamp.time_since_epoch())
                        .count() %
                    1000;
    std::ostringstream line;
    line << std::put_time(&local, "%Y-%m-%d %H:%M:%S") << '.' << std::setfill('0')
         << std::setw(3) << ms << ' ' << threadLabel() << ' '
         << kNames[static_cast<int>(level)] << ' ' << message << '\n';
    std::lock_guard<std::mutex> lock(file->mutex);
    file->out << line.str() << std::flush;
  });
  return true;
}

inline bool Logger::logToFileFromEnvironment(const char* variable) {
  const char* path = std::getenv(variable);
  if (!path || !*path || !logToFile(path))
    return false;
  setLevel(Level::Debug);
  return true;
}

inline std::uint64_t Logger::threadId() noexcept {
  // Queried from the system once per thread.
  thread_local const std::uint64_t id = [] {
#if defined(__APPLE__)
    std::uint64_t tid = 0;
    pthread_threadid_np(nullptr, &tid);
    return tid;
#elif defined(__linux__)
    return static_cast<std::uint64_t>(syscall(SYS_gettid));
#elif defined(_WIN32)
    return static_cast<std::uint64_t>(GetCurrentThreadId());
#else
    return static_cast<std::uint64_t>(
        std::hash<std::thread::id>()(std::this_thread::get_id()));
#endif
  }();
  return id;
}

inline std::string Logger::threadLabel() {
  std::ostringstream label;
#ifdef __APPLE__
  label << "0x" << std::hex;
#endif
  label << threadId();
  return label.str();
}

inline void Logger::setContext(const std::string& context) {
  std::lock_guard<std::mutex> lock(g_logMutex);
  g_context = context;
}

inline std::string Logger::getContext() {
  std::lock_guard<std::mutex> lock(g_logMutex);
  return g_context;
}

inline void Logger::setLevel(Level level) noexcept { g_logLevel.store(level); }

inline Logger::Level Logger::getLevel() noexcept { return g_logLevel.load(); }

inline void Logger::emit(Level level, std::chrono::system_clock::time_point timestamp,
                         const std::string& message) {
  // The context and the handler are read under the lock, but the handler runs
  // without the lock held. The mutex is not recursive, so a handler that logs or
  // reads the context would otherwise deadlock.
  LogHandler handler;
  std::string finalMessage;
  {
    std::lock_guard<std::mutex> lock(g_logMutex);
    finalMessage = g_context.empty() ? message : "[" + g_context + "] " + message;
    handler = g_logHandler;
  }

  if (handler) {
    handler(level, timestamp, finalMessage);
  }
}

inline std::tm Logger::localTime(std::chrono::system_clock::time_point timestamp) {
  std::time_t time = std::chrono::system_clock::to_time_t(timestamp);
  std::tm local_time{};
#ifdef _WIN32
  // Microsoft’s localtime_s expects arguments in reverse order compared to C11's
  // localtime_s:
  localtime_s(&local_time, &time);
#else
  // POSIX
  localtime_r(&time, &local_time);
#endif
  return local_time;
}

inline void Logger::defaultLogHandler(Level level,
                                      std::chrono::system_clock::time_point timestamp,
                                      const std::string& message) {
  const std::tm local_time = localTime(timestamp);

  // Level prefix
  const char* levelStr = "";
  switch (level) {
    case Level::Debug:
      levelStr = "DEBUG";
      break;
    case Level::Info:
      levelStr = "INFO";
      break;
    case Level::Warning:
      levelStr = "⚠️WARN";
      break;
    case Level::Error:
      levelStr = "❌ERROR";
      break;
    case Level::Off:  // no message is logged at Off
      break;
  }

  // Write formatted log message to stdout (not stderr)
  // In plugin contexts, stderr may not be captured by host applications
  std::cout << "[" << std::put_time(&local_time, "%Y-%m-%d %H:%M:%S") << "][" << levelStr
            << "][" << threadLabel() << "] " << message << '\n'
            << std::flush;
}

/**
 * @brief String formatter with {} placeholders (similar to std::format)
 *
 * In C++20, an unqualified call with a std:: argument, such as a std::string,
 * also finds std::format, and the call is ambiguous. Write openfx::format().
 *
 * @param fmt Format string with {} placeholders
 * @param args Arguments to format
 * @return Formatted string
 */
template <typename... Args>
std::string format(const std::string& fmt, Args&&... args) {
  std::ostringstream oss;
  format_impl(oss, fmt.c_str(), std::forward<Args>(args)...);
  return oss.str();
}

/**
 * @brief Implementation detail for the string formatter
 *
 * @param oss Output string stream
 * @param fmt Format string
 */
inline void format_impl(std::ostringstream& oss, const char* fmt) { oss << fmt; }

/**
 * @brief Implementation detail for the string formatter
 *
 * @param oss Output string stream
 * @param fmt Format string
 * @param value Value to format
 * @param args Remaining arguments
 */
template <typename T, typename... Args>
void format_impl(std::ostringstream& oss, const char* fmt, T&& value, Args&&... args) {
  const char* pos = std::strchr(fmt, '{');
  while (pos && pos[1] != '}')  // a brace that doesn't start a placeholder is plain text
    pos = std::strchr(pos + 1, '{');
  if (!pos) {
    oss << fmt;
    return;
  }
  oss.write(fmt, pos - fmt);
  oss << value;
  format_impl(oss, pos + 2, std::forward<Args>(args)...);
}

}  // namespace openfx

OPENFX_HIDDEN_END
