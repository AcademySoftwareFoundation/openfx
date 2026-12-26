# OFX Documentation

This is the documentation directory for OFX, the open visual effects standard.

## Documentation Architecture

The OpenFX documentation system combines several tools:

1. **Doxygen** - Parses C/C++ header files in the `include` directory to extract API documentation from comments
2. **Breathe** - A Sphinx extension that bridges Doxygen XML output with Sphinx
3. **Sphinx** - Processes ReStructured Text (.rst) files and Doxygen output to generate the final HTML documentation
4. **Python scripts** - `scripts/gen-props.py` generates C++ metadata headers; `scripts/gen-props-doc.py` generates RST reference pages from inline metadata in the headers

The documentation is organized into:
- **Reference manual** - API documentation generated from Doxygen comments in the header files
- **Guide** - Tutorial content with examples in ReStructured Text
- **Release notes** - Version-specific information

## Building Docs

Buildthedocs.io will auto-build whenever changes are pushed to master.
But to build the docs yourself, e.g. to check that your updates look
right, you can do your own doc build.

### Prerequisites

* Install doxygen (Linux: `sudo apt install doxygen`)
* Create a python3 virtualenv: `python -mvenv ofx-docgen` (may need to do `apt install python3.8-venv` first)
* Activate it: `source ofx-docgen/bin/activate`
* Install the python requirements in that virtualenv (e.g. Sphinx): `pip install -r Documentation/pipreq.txt`

(Virtualenv is recommended, but not required; you could install the reqs into your
system python if you like.)

### Build Process

The simplest way to build the documentation is to run the build script:

```bash
cd Documentation
./build.sh
```

This script performs the following steps:

1. Generates property and property-set RST reference pages from inline `@propdef`/`@propset` metadata using `scripts/gen-props-doc.py`
2. Builds Doxygen documentation from the header files (using `include/doxy-filter.sh` to turn each property's metadata into Type, Dimension and Default bullets)
3. Uses Breathe to collect Doxygen API docs
4. Builds the final HTML documentation with Sphinx

After building, you can view the documentation at:
`file:///path/to/your/ofx/openfx/Documentation/build/index.html`

If you want to run the steps manually, you can follow the steps in `build.sh`.

## Documentation Writing Guide

### Doxygen Documentation

Doxygen is used to document C/C++ code in the source and headers. The main Doxygen configuration is in `include/ofx.doxy`.

#### Key Doxygen Features Used in OpenFX

* **Groups** - Organize related items together
  ```c
  /** \defgroup PropertiesAll Property Suite */
  /** \ingroup PropertiesAll */
  /** \addtogroup PropertiesAll @{ ... @} */
  ```

* **Documentation Comments** - Document functions, structs, defines, etc.
  ```c
  /**
   * \brief Brief description
   *
   * Detailed description that can span
   * multiple lines
   *
   * \param paramName Description of parameter
   * \return Description of return value
   */
  ```

* **Cross-references** - Link to other documentation elements
  ```c
  /** See \ref kOfxImageEffectPropSupportedPixelDepths */
  ```

### ReStructured Text (RST) Documentation

RST files are used for the prose documentation in the `/Documentation/sources` directory.

#### Key RST Features Used in OpenFX

* **Section Headers** - Create hierarchy with underlines
  ```rst
  Section Title
  ============

  Subsection Title
  ---------------
  ```

* **Internal Links** - Create references between sections
  ```rst
  .. _target-name:

  Section Title
  ============

  See :ref:`target-name` for more information.
  ```

* **Code Blocks** - Display code examples
  ```rst
  .. code-block:: c

     #define kOfxImageEffectPluginRenderThreadSafety "OfxImageEffectPluginRenderThreadSafety"
  ```

* **Including Files** - Embed external file content
  ```rst
  .. literalinclude:: ../examples/basic.cpp
     :language: cpp
     :lines: 10-20
  ```

* **Doxygen Integration** - Include Doxygen-documented items
  ```rst
  .. doxygendefine:: kOfxImageEffectPropSupportsMultiResolution

  .. doxygenfunction:: OfxGetPropertySet

  .. doxygenstruct:: OfxRectD
     :members:
  ```

* **Cross-domain References** - Link to C/C++ elements
  ```rst
  :c:macro:`kOfxImageEffectPropSupportsOverlays`
  :cpp:class:`OfxImageEffectStruct`
  :c:struct:`OfxRectD`
  :c:func:`OfxGetPropertySet`
  ```

### Breathe Integration

The Breathe extension bridges Doxygen and Sphinx, enabling:

* Automatic generation of API documentation pages
* Full cross-referencing between RST and Doxygen content
* Consistent styling across all documentation

## Documentation Maintenance Tips

1. **Common Issues**
   - Missing cross-references - Check spelling of target names
   - Doxygen parse errors - Check comment formatting
   - Breathe integration issues - Check Doxygen XML output

2. **Adding New Documentation**
   - For new API elements: Add Doxygen comments to header files
   - For new concepts/guides: Create new RST files in `sources/Guide`
   - For property references: They're automatically generated from inline metadata in headers (see below)

3. **Testing Changes**
   - Always build documentation locally before submitting changes
   - Check for warning messages during the build process
   - Review the HTML output to ensure proper formatting and cross-references

## Property and Action Metadata

Properties, property sets, and actions are documented using inline YAML
metadata blocks embedded in doxygen comments in the C header files
(`include/ofx*.h`). These blocks are parsed by `scripts/gen-props.py` (to
generate C++ metadata headers, and `include/ofxMetadata.json` for other
languages) and `scripts/gen-props-doc.py` (to generate RST reference pages). A
doxygen input filter (`include/doxy-filter.sh`) turns each `@propdef` block
into "Type", "Dimension" and "Default" bullets in the API reference. It omits
the other keys and the `@actiondef` blocks.

### `@propdef` — Property Definitions

A `@propdef` block goes inside the `/** ... */` doxygen comment for a
property `#define`. It must appear at the **end** of the comment, just
before the closing `*/`. Everything before `@propdef` is treated as
the doxygen documentation; everything after it is parsed as YAML.

```c
/** @brief Unique name of the plug-in.

    - Type - C string X 1
    - Property Set - host descriptor (read only)
    - Valid Values - the unique name of the plug-in

    @propdef
    type: string
    dimension: 1
*/
#define kOfxPropName "OfxPropName"
```

Supported YAML fields:

| Field         | Description                                          | Example                              |
|---------------|------------------------------------------------------|--------------------------------------|
| `type`        | Property type, or `valueType` for the parameter's value type (see `@propset`) | `string`, `int`, `double`, `pointer`, `bool`, `enum`, `valueType` |
| `dimension`   | Number of values (integer or `N`), or `valueStruct` for the parameter's number of values (see `@propset`) | `1`, `2`, `N`, `valueStruct` |
| `values`      | List of valid enum/string values                     | `["false", "true", "needed"]`        |
| `default`     | Default value                                        | `"false"`, `0`                       |
| `introduced`  | Version when this property was added                 | `"1.4"`                              |
| `deprecated`  | Version when this property was deprecated            | `"1.4"`                              |
| `hostOptional` | A host need not support this property; give it only when true | `true`                  |
| `struct`      | The struct the values form, in order, for a property of fixed dimension | `point`, `range`, `rect`, `rgb` |
| `enum`        | Required for `type: enum`: the enum the values belong to, or `none` (see [Enum properties](#enum-properties)) | `PixelDepth`, `none` |
| `enumerators` | The enum's values in order, and any enumerator names; on one of the enum's properties only (see [Enum properties](#enum-properties)) | `[OfxBitDepthByte, OfxBitDepthShort]` |

These are the values of `struct`, and the C type for each:

| `struct` | Dimension | Members      | C type                   |
|----------|-----------|--------------|--------------------------|
| `point`  | 2         | x, y         | `OfxPointD`, `OfxPointI` |
| `range`  | 2         | min, max     | `OfxRangeD`, `OfxRangeI` |
| `rect`   | 4         | x1, y1, x2, y2 | `OfxRectD`, `OfxRectI` |
| `rgb`    | 3         | r, g, b      | `OfxRGBColourD`          |
| `rgba`   | 4         | r, g, b, a   | `OfxRGBAColourD`         |
| `point3D` | 3        | x, y, z      | none; `Ofx3DPointD`, `Ofx3DPointI` in C++ |

If a property's two numbers are a point or a range, give `struct`, since the
dimension doesn't say which. The C++ bindings use the C type to read and write
the property.

The property's C name and string value come from the `#define` that follows the
block. `gen-props.py` reports an error for any other field, and for unknown keys
in `@propset` and `@actiondef` blocks.

#### Enum properties

Every property of `type: enum` has an `enum` key, which is either the name of an
enum, such as `PixelDepth`, or `none`. Several properties can use the same enum.
For example, `kOfxImagePropField`, `kOfxImageEffectPropFieldToRender`,
`kOfxImageClipPropFieldOrder` and `kOfxImageClipPropFieldExtraction` all use
`Field`. An enum's name is CamelCase, and its values are all the values of the
properties that use it.

For each enum, the C++ bindings generate:

- an `enum class` in `openfx-cpp/include/openfx/ofxEnums.h`
- functions to convert it to and from the property values, such as
  `pixelDepthName()` and `pixelDepthFromName()`
- a getter that returns the enum, for each property that uses it, such as
  `depthEnum()` and `fieldOrderEnum()`, or `supportedPixelDepthsEnums()` for a
  list

`include/ofxMetadata.json` also lists the enums, for bindings in other languages.

Use `enum: none` for a flag, whose values are "false" and "true". The C++ setter
for a flag also takes a bool. `kOfxImageEffectPropOpenGLRenderSupported` is a
flag too, although it can also be "needed".

An enumerator's name is the C name of its value, without the prefix that all the
enum's values share: `kOfxBitDepthByte` becomes `PixelDepth::Byte`, and
`kOfxImageFieldLower` becomes `Field::Lower`. The prefix always ends just before a
capital letter.

By default, every property that uses an enum must list the same values in the same
order, and the enumerators are in that order. To change this, add an
`enumerators` key to one of the properties. It lists all the enum's values, in the
order of the enumerators. Each property can then list any of those values, in any
order.

An entry in `enumerators` can also give the enumerator's name, as
`value: Enumerator`. Use this if the value has no `#define`, or if the name taken
from the `#define` would be a poor one. `PixelDepth` uses `enumerators` to keep
the order its enumerators had before they were generated:

```yaml
    enum: PixelDepth
    enumerators:
      - OfxBitDepthByte
      - OfxBitDepthShort
      - OfxBitDepthFloat
      - OfxBitDepthHalf
      - OfxBitDepthNone
```

To give a flag an enum, you would need to name the enumerators, since "false",
"true" and "needed" have no `#define`:

```yaml
    enumerators:
      - "false": Unsupported      # quote "false" and "true", which YAML reads as booleans
      - "true": Supported
      - needed: Needed
```

Code may depend on the order of the enumerators, so add a new value at the end.
`gen-props.py` stops with an error if an enum property has no `enum`, if the
properties that use an enum have different values, or if an enumerator has no name
or has the same name as another. The message says what to change.

#### Adding a property

Write the `@propdef` with the `#define`, then add the property to each
`@propset` or `@actiondef` that has it, and regenerate. For an enum
property, choose its `enum`:

- **Values that an enum already has.** Use that enum. `Field` has an
  `enumerators` list, so a property that uses it can list only some of the
  values. A field order, for example, has three:

  ```yaml
      type: enum
      dimension: 1
      values:
        - OfxFieldNone
        - OfxFieldLower
        - OfxFieldUpper
      enum: Field
  ```

  If the enum has no `enumerators`, the new property must list the same
  values, in the same order, as its other properties.

- **New values.** Choose a new enum name. `gen-props.py` generates the enum,
  with an enumerator for each value, as for
  `kOfxImageEffectPluginRenderThreadSafety`:

  ```yaml
      type: enum
      dimension: 1
      values:
        - OfxImageEffectRenderUnsafe
        - OfxImageEffectRenderInstanceSafe
        - OfxImageEffectRenderFullySafe
      enum: RenderThreadSafety
  ```

- **A flag.** Use `enum: none`:

  ```yaml
      type: enum
      dimension: 1
      values: ["false", "true"]
      enum: none
  ```

To add a value to an existing enum property:

1. Add its `#define`, and add the value at the end of the property's `values`.
2. If the enum has `enumerators`, add the value at the end of that list too.
   Otherwise, add the value to every property that uses the enum, or add an
   `enumerators` list to one of them, with the old values in their order and the
   new value at the end.
3. Update any C++ code that switches on the enum, such as `bytesPerChannel()` for
   `PixelDepth`. Compilers warn about a switch that doesn't handle every value.

### `@propset` — Property Set Definitions

A `@propset` block defines which properties belong to a named property
set (e.g., the set of properties on an image effect descriptor). These
are standalone `/** ... */` comments, not attached to a `#define`.

```c
/** @propset EffectDescriptor
    write: plugin
    props:
      - OfxPropLabel
      - OfxPropShortLabel
      - OfxPluginPropFilePath | write=host
      - OfxImageEffectPropCPURenderSupported | host_optional=true
*/
```

- `write:` sets the default write permission (`plugin` or `host`)
- `valueType:` is the type of a parameter's values: `int`, `double`, `string`,
  `pointer`, or `bool` for an `int` that is 0 or 1. Use it only in a parameter
  type's set. In the `@propdef` of a property that has the same type as the
  parameter's values, such as `OfxParamPropDefault` or `OfxParamPropMin`, use
  `type: valueType`.
- `valueStruct:` is the struct that a parameter's values form: `point`, `rgb`,
  `rgba` or `point3D`. Use it only in the set of a parameter type that has
  several values. The generated accessors then use the struct for the default and
  the ranges. (The C API has no struct for a 3D point, so the C++ bindings define
  `Ofx3DPointD` and `Ofx3DPointI`.) In the `@propdef` of a property that has one
  value for each of the parameter's values, such as `OfxParamPropDefault` or
  `OfxParamPropDimensionLabel`, use `dimension: valueStruct`. The dimension is 1
  in a set that has no `valueStruct`.
- Each property in `props:` can be followed by `|` and comma-separated modifiers:
  - `write=host` (or `plugin`, or `all` for both) overrides the write permission
    for this property.
  - `optional` or `host_optional=true` means that a host may leave the property
    out of the set. The generated C++ accessors then don't treat a missing
    property as an error. Use `optional` for a property that the host writes, such
    as an action argument. Use `host_optional=true` for a property that the plugin
    writes, since `optional` could look as if it means that the plugin doesn't
    have to set it.

### `@propsetdef` — Reusable Property Lists

When multiple property sets share a common subset of properties, use
`@propsetdef` to define the shared list, then reference it with `_REF`:

```c
/** @propsetdef ParamCommon
    - OfxPropType
    - OfxPropName
    - OfxPropLabel
*/

/** @propset ParamInteger
    write: plugin
    valueType: int
    props:
      - ParamCommon_REF
      - OfxParamPropDefault
*/
```

`ParamCommon_REF` expands to all the properties listed in the
`ParamCommon` `@propsetdef` block.

### `@actiondef` — Action Argument Definitions

An `@actiondef` block lists the properties passed in `inArgs` and
`outArgs` for an action. Like `@propdef`, it goes at the **end** of
the doxygen comment, just before `*/`.

```c
/** @brief Called when something in the instance is changed.

    @param handle handle to the plug-in instance
    @param inArgs has the following properties
        - \ref kOfxPropType the type of the thing that changed
        - \ref kOfxPropName the name of the thing that changed
        - \ref kOfxPropChangeReason what triggered the change

    @actiondef
    inArgs:
      - OfxPropType
      - OfxPropName
      - OfxPropChangeReason
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxImageEffectPropThumbnailRender | optional
    outArgs:
*/
#define kOfxActionInstanceChanged "OfxActionInstanceChanged"
```

An argument can have the same `|` modifiers as a `@propset` entry. Use `optional`
for one that a host may leave out, such as an argument that is only present if the
host supports a feature.

Property names in `inArgs`/`outArgs` use the string name (without the
`k` prefix), matching the `@propdef` key. Use an empty value or `[]`
for actions with no args on that side.

### Validation

Run `scripts/gen-props.py` to validate the metadata. It checks that:

- Every property with a `@propdef` is referenced in at least one
  `@propset` or `@actiondef`
- All property names referenced in `@propset` and `@actiondef` blocks
  have corresponding `@propdef` definitions
- No duplicate property or property set names exist

### `include/ofxMetadata.json`: the Metadata for Other Languages

`scripts/gen-props.py` also writes the metadata, and the values of the headers'
`#define`s, to `include/ofxMetadata.json`, so that bindings for other languages
don't need to parse the headers. The file is committed, like the generated C++
headers, and is included in a release's header archive.

Entries are keyed by C name (`kOfxPropLabel`), and `value` is the string value
(`OfxPropLabel`). The file has these sections:

- `properties`: every property, with these keys:
  - `type`: a list of types.
  - `dimension`: the number of values, or 0 if it can be any number.
  - `typeFrom`: `valueType`, if the type is the type of the parameter's values.
  - `dimensionFrom`: `valueStruct`, if there is one value for each of the
    parameter's values. `dimension` is then 0.
  - `values`: for an enum property, the C name and string value of each value. The
    C name is null if the value has no `#define`.
  - `enum`, `default`, `introduced`, `deprecated`, `hostOptional` and `struct`: the
    same as in the `@propdef`. An enum property without `enum` has `enum: none` in
    its `@propdef`.
  - `doc`: the text of the doxygen comment.
- `enums`: every enum, with the C names of the `properties` that use it, and its
  `values` in order. Each value has a C name (or null), a string value, and an
  `enumerator`, which is the name that the C++ bindings use.
- `propertySets`: every property set, with the side that writes it by default
  (`write`), the `valueType` and `valueStruct` of a parameter type's set, the
  fragments that it `includes`, and its `props` in order, including those from the
  fragments. Each entry in `props` has the property's C name and the side that
  writes it, and `hostOptional` if a host may leave it out.
- `fragments`: every `@propsetdef`, with the sets that use it.
- `actions`: every action, with its `inArgs` and `outArgs`. The custom parameter
  interpolation function, `CustomParamInterpFunc`, is a typedef and not a
  `#define`, so its `value` is null.
- `paramTypes`: every parameter type, with its property set, value type and value
  struct.
- `suites`, `statusCodes` and `nativeColourConfig`: the suite versions, the status
  codes, and the native colour config's colourspaces.

A new `formatVersion` means a change that could break code that reads the file: a
key was removed or renamed, or a value has a different type or meaning. A new key
doesn't change the version, so ignore any key that you don't know.

`include/ofxMetadata.schema.json` is a JSON Schema (draft 2020-12) for the file.
`scripts/gen-props.py` checks its output against the schema before it writes the
file, and also checks that every property, fragment and property set that the file
refers to is defined in it. The schema doesn't allow unknown keys, so if you add a
key to the JSON, add it to the schema too. If you validate the file, use the schema
from the same release.
