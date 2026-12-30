# Logging in openfx-cpp

`openfx/ofxLog.h` is a small thread-safe logger with `{}`-style formatting.

## Basic usage

```cpp
#include "openfx/ofxLog.h"

// Log simple messages
openfx::Logger::debug("Entering initialization routine");
openfx::Logger::info("Application started");
openfx::Logger::warn("Resource usage is high");
openfx::Logger::error("Operation failed");

// Log with formatting (similar to std::format)
openfx::Logger::debug("Loaded config from {}", config_path);
openfx::Logger::info("Processing resource: {}", resource_id);
openfx::Logger::warn("Memory usage: {}MB", memory_usage);
openfx::Logger::error("Failed to process item {} in category {}", item_id, category);
```

## Log levels

There are four levels, from lowest to highest: `Debug`, `Info`, `Warning` and `Error`. The
default level is `Info`, so debug messages aren't logged. `setLevel` sets the lowest level to
log, and `Level::Off` turns logging off:

```cpp
// Only log warnings and errors
openfx::Logger::setLevel(openfx::Logger::Level::Warning);

// Enable debug messages
openfx::Logger::setLevel(openfx::Logger::Level::Debug);

// Log nothing at all
openfx::Logger::setLevel(openfx::Logger::Level::Off);

openfx::Logger::Level current = openfx::Logger::getLevel();
```

Messages below the current level are not formatted or passed to the log handler, but their
arguments are still evaluated. If an argument takes a long time to compute, check the level
first:

```cpp
if (openfx::Logger::getLevel() <= openfx::Logger::Level::Debug)
  openfx::Logger::debug("State: {}", describeState());
```

## Logging to a file

Many hosts discard a plugin's standard output. `logToFile` appends the log to a file instead.
Each message is one line, with the local time to the millisecond, the thread and the level.
Each line is flushed as it is written, so the last message is in the file even if the host
crashes:

```cpp
openfx::Logger::logToFile("/tmp/myplugin.log");  // false if it can't be opened
```

```
2026-10-25 06:00:13.482 0x1d2c3 debug OfxImageEffectActionRender ...
2026-10-25 06:00:13.519 0x1d2c3 debug OfxImageEffectActionRender -> kOfxStatOK
```

`logToFileFromEnvironment` lets a user turn this on without rebuilding the plugin. If the
environment variable is set to a file path, it logs to that file and sets the level to Debug.
Call it once, early, for example from `OfxGetPlugin`:

```cpp
openfx::Logger::logToFileFromEnvironment("MYPLUGIN_LOG");
```

## Tracing a plugin's actions

At debug level, `ImageEffectPlugin` and `InteractPlugin` log each action before handling it,
and then log the status it returned. This includes the status returned for an exception.
Actions sent to an overlay are marked `interact`. If a host crashes, the log shows which action
was in progress and what the earlier ones returned.

You can also log the parameter values used for each render. Record the parameter names as you
define them, with `ParamSet::rememberNames`, and log `ParamSet::valuesChanged`. It returns every
value that isn't at its default, as `name=value`, on one line. If a render never finishes, you
can use the last such line to try it again:

```cpp
// In describeInContext
params_.clear();
ParamSet params = effect.params();
params.rememberNames(params_);
params.defineDouble("scale");

// In render
if (Logger::getLevel() <= Logger::Level::Debug)
  Logger::debug("render at {}: {}", time, effect.params().valuesChanged(params_, time));
```

The level check avoids reading the values if the line won't be logged. A spatial parameter with
a normalised default is always listed, because its value is in canonical coordinates and its
default is in normalised coordinates.

## Thread IDs

The default and file handlers include the ID of the thread that logged each line, in the same
form as the system's debugger: lldb's thread ID on macOS (in hex), the kernel thread ID (gdb's
LWP) on Linux, and `GetCurrentThreadId()` on Windows. You can use it to follow one of several
renders that run at the same time, or to find the thread in the debugger.

`Logger::threadId()` returns the calling thread's ID. A custom handler runs on the thread that
logged the message, so it can call `threadId()` too.

## Custom log handlers

To send the messages somewhere else, set a log handler. `setLogHandler(nullptr)` restores the
default.

```cpp
// Write to a file in a different format
std::shared_ptr<std::ofstream> logfile = 
    std::make_shared<std::ofstream>("application.log", std::ios::app);
    
openfx::Logger::setLogHandler(
    [logfile](openfx::Logger::Level level, 
             std::chrono::system_clock::time_point timestamp,
             const std::string& message) {
        // Convert timestamp to local time
        std::time_t time = std::chrono::system_clock::to_time_t(timestamp);
        std::tm local_tm = *std::localtime(&time);
        
        // Level to string
        const char* levelStr = "";
        switch (level) {
            case openfx::Logger::Level::Debug:   levelStr = "DEBUG"; break;
            case openfx::Logger::Level::Info:    levelStr = "INFO"; break;
            case openfx::Logger::Level::Warning: levelStr = "WARN"; break;
            case openfx::Logger::Level::Error:   levelStr = "ERROR"; break;
            case openfx::Logger::Level::Off:     break;  // never passed to a handler
        }
        
        // Write to file
        *logfile << "["
                << std::put_time(&local_tm, "%Y-%m-%d %H:%M:%S")
                << "]["
                << levelStr
                << "] "
                << message
                << std::endl;
    }
);
```

## String formatting

Each `{}` in a message is replaced by the next argument, as in `std::format`, but format
specifiers such as `{:x}` aren't supported:

```cpp
// Single placeholder
openfx::Logger::info("Processing file: {}", filename);

// Multiple placeholders 
openfx::Logger::info("Transfer completed: {} bytes in {} seconds", bytes, seconds);

// You can also use the formatter directly
std::string msg = openfx::format("User {} logged in from {}", username, ip_address);
```

## Default log format

The default log handler writes messages as:

```
[YYYY-MM-DD HH:MM:SS][LEVEL][THREAD] Message
```

For example, on macOS:
```
[2025-02-28 14:30:44][DEBUG][0x1d2c3] Loaded config from /etc/openfx/config.json
[2025-02-28 14:30:45][INFO][0x1d2c3] Application started
[2025-02-28 14:30:46][WARN][0x1d2c9] Memory usage above threshold: 85%
[2025-02-28 14:30:47][ERROR][0x1d2c3] Failed to connect to database
```

## Thread safety

You can log from several threads at once. The handler is called without a lock held, so it can
log messages itself, but it may also be called from several threads at once. A custom handler
must use a lock if its output needs one.

## Exceptions

A log call never throws. If formatting a message or running the handler throws an exception, the
message is lost. You can therefore log anywhere, including in a function that is called through
a C function pointer, where an exception must not escape.

To log an `OfxException`:

```cpp
try {
    // Some operation
} catch (const openfx::OfxException& e) {
    openfx::Logger::error("{} (status {})", e.what(), e.code());
}
```

-------------
Copyright OpenFX and contributors to the OpenFX project.

`SPDX-License-Identifier: BSD-3-Clause`

