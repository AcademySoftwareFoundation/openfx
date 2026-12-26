# Host-Specific Properties

This example shows how a host can define its own properties, so that plugins can
use them through `PropertyAccessor` with the same compile-time checks as the
standard properties. It doesn't require any change to the OpenFX headers.

## Overview

The host lists its properties in a YAML file, and generates a header from it with
`scripts/gen-props.py host-metadata`. The header defines the properties in the
host's own namespace. The host ships the header to plugin developers, who include
it and use the properties by `PropId`, as in `get<myhost::PropId::...>()`.

### How it works

`PropertyAccessor` uses `template<auto id>` to accept any enum type:

```cpp
template<auto id>
auto get() {
  using Traits = PropTraits_t<id>;  // Uses ADL to find correct namespace
  // ...
}
```

`PropTraits_t` finds the traits for an enum value through argument-dependent lookup
(ADL):

```cpp
template<auto id>
using PropTraits_t = decltype(
  prop_traits_helper(std::integral_constant<decltype(id), id>{})
);
```

Each namespace provides a `prop_traits_helper` function for its `PropId` enum:

```cpp
// In openfx namespace:
template<PropId id>
properties::PropTraits<id> prop_traits_helper(std::integral_constant<PropId, id>);

// In myhost namespace:
template<PropId id>
properties::PropTraits<id> prop_traits_helper(std::integral_constant<PropId, id>);
```

For a `myhost::PropId`, the argument type is
`std::integral_constant<myhost::PropId, ...>`. That type is associated with the
`myhost` namespace, so the compiler finds `myhost::prop_traits_helper`.

## For Hosts: Defining Custom Properties

### Step 1: Define Properties in YAML

Create a YAML file following the OpenFX property schema:

```yaml
# myhost-props.yml
properties:
  MyHostViewerProcess:
    name: "com.example.myhost.ViewerProcess"
    type: string
    dimension: 1
    description: "MyHost viewer process name (color management display transform)"
    valid_for:
      - "Effect Descriptor"
      - "Effect Instance"
```

An `enum` property also lists its `values`, which plugins can read through
`openfx::EnumValue<id>` and check with `EnumValue<id>::isValid()`:

```yaml
  MyHostRenderQuality:
    name: "com.example.myhost.RenderQuality"
    type: enum
    dimension: 1
    values:
      - "com.example.myhost.RenderQualityDraft"
      - "com.example.myhost.RenderQualityFinal"
```

**Naming Convention**: Use reverse-DNS notation:
- `com.company.product.PropertyName`
- Examples: `com.example.myhost.ViewerProcess`, `com.example.othereditor.Timeline`

### Step 2: Generate Metadata Header

Use the OpenFX `gen-props.py` script:

```bash
python scripts/gen-props.py host-metadata \
  myhost-props.yml \
  -o myhost/myhostPropsMetadata.h \
  -n myhost
```

Besides the C++ metadata, the header defines a C name for each property, as
the OFX headers do for their properties: `#define kMyHostViewerProcess
"com.example.myhost.ViewerProcess"`. The C name is `k` followed by the
property's key, unless the property has a `cname:` key. If the host also has a C
header that defines the same names, include that one first. The generated header
doesn't redefine them, and a `static_assert` checks that the two definitions are
the same.

### Step 3: Distribute Header to Plugin Developers

Provide the generated header file to plugin developers in your SDK:

```
MyHostSDK/
  include/
    myhost/
      myhostPropsMetadata.h
```

## For Plugin Developers: Using Host Properties

### Step 1: Include Host Header

```cpp
#include <openfx/ofxPropsAccess.h>     // OpenFX core
#include <myhost/myhostPropsMetadata.h> // Host-specific
```

### Step 2: Use the Properties

```cpp
using namespace openfx;

void describe(OfxImageEffectHandle effect, const SuiteContainer& suites) {
  PropertyAccessor props(effect, suites);

  // Standard OpenFX property
  props.set<PropId::OfxPropLabel>("My Effect");

  // Host-specific property (fully qualified). A string is returned as a
  // CStringView, and == compares its content.
  try {
    auto value = props.get<myhost::PropId::MyHostViewerProcess>();
    Logger::info("Host property value: {}", value);
  } catch (const PropertyNotFoundException&) {
    // Not running in MyHost, or property not supported
  }
}
```

### Step 3: Handle Missing Properties

Other hosts don't have your host's properties. By default, reading or writing a
property that a host doesn't have throws `PropertyNotFoundException`. To read or
write a property that may be missing:

```cpp
// Method 1: soft() returns a copy of the accessor. If the property is missing or
// has no values, a read returns 0, 0.0, "" or nullptr, depending on its type.
// Writing a missing property does nothing.
CStringView path = props.soft().get<myhost::PropId::MyHostProjectPath>();
if (!path.empty()) {
  // Use the value
}

// Method 2: find() returns std::nullopt if the property is missing or has no
// values, so you can tell that from an empty string
if (auto name = props.find<myhost::PropId::MyHostNodeName>()) {
  // Use *name
}

// Method 3: check first
if (props.exists<myhost::PropId::MyHostNodeColor>()) {
  auto colour = props.getAll<myhost::PropId::MyHostNodeColor>();
  // Use the value
}
```

Any other failure, such as a bad handle or a value of the wrong type, still
throws an exception from `soft()` and `find()`.

## Examples

The `myhost/` directory provides a template for hosts to follow. The
TestProps example plugin (`Examples/TestProps/testProperties.cpp`) reads and
writes the myhost properties, and the TestProps build checks that the header
compiles.
