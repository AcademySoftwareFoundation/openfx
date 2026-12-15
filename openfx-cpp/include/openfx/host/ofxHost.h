// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include "openfx/host/ofxPropSetAccessors.h"
#include "openfx/host/ofxPropertySet.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::host {

// The three things every host gives a plugin: the OfxHost struct, the
// "ImageEffectHost" property set that the struct points to, and the suites the
// plugin may fetch through the struct.
//
// Nothing here describes a particular host. A host fills in its identity and
// capabilities through accessor(), and registers the suites it offers in
// suites(). Those are the host's own suites, the suites that openfx::host
// implements on its effect model (PropertySet::suite(), effectSuite(),
// paramSuite() and so on), and the generic memory, multithread, message,
// progress and timeline suites, which addDefaultSuites(suites()) adds. A host
// that builds its own OfxHost passes that struct to Plugin::load(OfxHost*)
// instead.
class Host {
 public:
  Host() : props_(this) {
    ofx_.host = props_.handle();
    ofx_.fetchSuite = &Host::fetchSuite;
  }

  // The property set holds a back-pointer to this Host, so neither object may
  // move.
  Host(const Host&) = delete;
  Host& operator=(const Host&) = delete;

  // The struct a plugin receives through setHost, valid for the lifetime of
  // this Host.
  OfxHost* ofx() const { return const_cast<OfxHost*>(&ofx_); }

  PropertySet& props() { return props_; }
  const PropertySet& props() const { return props_; }

  SuiteContainer& suites() { return suites_; }
  const SuiteContainer& suites() const { return suites_; }

  // Type-safe setters for the host's own properties, for fluent use:
  //   host.accessor().setName("org.example.host").setLabel("Example");
  propsets::ImageEffectHost accessor() {
    return propsets::ImageEffectHost(props_.handle(), PropertySet::hostSuite());
  }

 private:
  // fetchSuite receives only the handle of the host's property set, so that
  // property set holds a back-pointer to its Host, the way an Image knows its
  // Clip.
  struct HostProperties : PropertySet {
    explicit HostProperties(Host* owner) : PropertySet("ImageEffectHost"), host(owner) {
      keepStrings();
    }
    Host* host;
  };

  // The C callback in OfxHost. No exception may unwind into the plugin through
  // this callback, so if the lookup throws, for example on a failed allocation,
  // the plugin gets no suite.
  static const void* fetchSuite(OfxPropertySetHandle handle, const char* name,
                                int version) noexcept {
    try {
      auto* props = static_cast<HostProperties*>(PropertySet::from(handle));
      if (!props || !props->host)
        return nullptr;
      const void* suite = props->host->suites_.find(name ? name : "", version);
      if (!suite)
        Logger::debug("suite not provided: {} v{}", name ? name : "", version);
      return suite;
    } catch (...) {
      logCurrentException("fetchSuite {} v{}", name ? name : "", version);
      return nullptr;
    }
  }

  HostProperties props_;
  SuiteContainer suites_;
  OfxHost ofx_{};
};

}  // namespace openfx::host

OPENFX_HIDDEN_END
