// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>

#include <exception>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "ofxLog.h"
#include "ofxStatusStrings.h"

namespace openfx {

/**
 * @brief An error status from the C API, and the base class of the exceptions below
 */
class OfxException : public std::runtime_error {
 public:
  /**
   * @brief Construct a new API exception
   * @param status Status from the C API
   * @param msg What failed. The exception's message also includes the status name
   */
  OfxException(OfxStatus status, const std::string& msg)
      : std::runtime_error(createMessage(msg, status)), error_code_(status) {}

  /**
   * @brief Get the error code
   * @return The error code from the C API
   */
  OfxStatus code() const noexcept { return error_code_; }

 private:
  OfxStatus error_code_;
  static std::string createMessage(const std::string& msg, OfxStatus status) {
    std::ostringstream oss;
    oss << "OpenFX error: " << msg << ": " << ofxStatusToString(status);
    return oss.str();
  }
};

/**
 * @brief Thrown when a property set doesn't have the requested property
 * (kOfxStatErrUnknown from the property suite, or kOfxStatReplyDefault for a
 * property that the host has no value for)
 */
class PropertyNotFoundException : public OfxException {
 public:
  using OfxException::OfxException;
};

/**
 * @brief Thrown when a clip lookup fails, with the host's status, or
 * kOfxStatErrBadHandle if the host returned kOfxStatOK without the clip
 */
class ClipNotFoundException : public OfxException {
 public:
  using OfxException::OfxException;
};

/**
 * @brief Thrown when clipGetImage fails, with the host's status, or
 * kOfxStatErrBadHandle for a null clip handle
 *
 * A clip that has no image at the requested time (kOfxStatFailed) is not a
 * failure; the resulting Image is empty.
 */
class ImageNotFoundException : public OfxException {
 public:
  using OfxException::OfxException;
};

/**
 * @brief Thrown when the host doesn't provide a suite that a wrapper needs
 * (kOfxStatErrMissingHostFeature)
 */
class SuiteNotFoundException : public OfxException {
 public:
  using OfxException::OfxException;
};

// ---------------------------------------------------------------------------
// The C boundary
// ---------------------------------------------------------------------------
//
// A function that the other side of the API calls through a C function pointer
// must not let a C++ exception escape, because unwinding into a C caller is
// undefined behaviour. Such functions include the suite functions a host provides,
// a plugin's setHost and main entry points, an overlay's entry point, and a thread
// function. The three functions below turn an exception into something a C caller
// can understand, and never throw exceptions themselves.

/**
 * @brief The status for the exception being handled
 *
 * For use inside a catch block. An OfxException becomes its code(),
 * std::bad_alloc becomes kOfxStatErrMemory, and anything else, or no exception
 * at all, becomes @p fallback.
 */
inline OfxStatus statusFromCurrentException(OfxStatus fallback) noexcept {
  const std::exception_ptr error = std::current_exception();
  if (!error)
    return fallback;
  try {
    std::rethrow_exception(error);
  } catch (const OfxException& e) {
    return e.code();
  } catch (const std::bad_alloc&) {
    return kOfxStatErrMemory;
  } catch (...) {
    return fallback;
  }
}

/**
 * @brief Log the exception being handled, as "<context>: <what()>"
 *
 * For use inside a catch block. @p context is a Logger format string, and
 * @p args fill its {} placeholders. Like every log call it never throws: a
 * message that fails to format is dropped.
 */
template <typename... Args>
void logCurrentException(const char* context, const Args&... args) noexcept {
  try {
    const std::exception_ptr error = std::current_exception();
    if (!error)
      return;
    const std::string where = ::openfx::format(context, args...);
    try {
      std::rethrow_exception(error);
    } catch (const std::exception& e) {
      Logger::error("{}: {}", where, e.what());
    } catch (...) {
      Logger::error("{}: unknown exception", where);
    }
  } catch (...) {  // NOLINT(bugprone-empty-catch): nowhere left to report it
  }
}

/**
 * @brief Run @p f, which returns an OfxStatus, so that no exception escapes
 *
 * Use this as the body of a C entry point. An exception thrown by @p f is logged
 * and converted to a status by statusFromCurrentException(), with @p fallback for
 * anything that is neither an OfxException nor an allocation failure.
 */
template <class F>
OfxStatus callAtCBoundary(F&& f, OfxStatus fallback = kOfxStatFailed) noexcept {
  try {
    return std::forward<F>(f)();
  } catch (...) {
    logCurrentException("exception at a C API boundary");
    return statusFromCurrentException(fallback);
  }
}

namespace detail {

// The body of a plugin's dispatch(). Runs @p f, an action's handler, which is
// allowed to throw. statusFromCurrentException() converts an exception to a status,
// with kOfxStatFailed, the specification's generic action failure, as the fallback.
// No exception escapes, not even one thrown while logging the caught exception. At
// debug level, the action and its status are logged, prefixed by @p kind.
template <class F>
OfxStatus runAction(const char* kind, const char* action, F&& f) noexcept {
  Logger::debug("{}{} ...", kind, action);
  OfxStatus status = kOfxStatFailed;
  try {
    status = std::forward<F>(f)();
  } catch (...) {
    logCurrentException("{}{}", kind, action);
    status = statusFromCurrentException(kOfxStatFailed);
  }
  Logger::debug("{}{} -> {}", kind, action, ofxStatusToString(status));
  return status;
}

}  // namespace detail

}  // namespace openfx
