// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <openfx/host/ofxHost.h>
#include <openfx/host/ofxPlugin.h>
#include <openfx/host/ofxPluginBinary.h>
#include <openfx/ofxColourspaces.h>

#include <string>

namespace testhost {

using openfx::host::Plugin;
using openfx::host::PluginBinary;

// The colour management style the host advertises. The style becomes a property
// in the host's own property set, which is built only once, so set the style
// before the first host() call. Only --colour-management sets it.
void setColourManagementStyle(openfx::ColourManagementStyle style);
openfx::ColourManagementStyle colourManagementStyle();

// The name the host gives itself (kOfxPropName), for a plugin that uses the
// name to tell hosts apart. Also set before the first host() call, by --host-name.
void setHostName(std::string name);

// Whether the host offers Metal render (OFX 1.5). Like the colour management
// style, this is set before the first host() call, by --gpu metal.
void setMetalRender(bool on);
bool metalRender();

// Whether the host offers CUDA render (OFX 1.5), with a CUDA stream. Also set
// before the first host() call, by --gpu cuda.
void setCudaRender(bool on);
bool cudaRender();

// The test host itself: its identity, its capabilities and the suites it
// provides, built once on first use.
openfx::host::Host& host();

}  // namespace testhost
