.. SPDX-License-Identifier: CC-BY-4.0

The C++ Bindings
================

``openfx-cpp`` is a header-only C++ library over the OpenFX C API, for plugins
and hosts. It does not replace the C API: every wrapper calls the same suites
as a C plugin or host, and you can use the raw handles at any point. It
adds:

* property access checked at compile time against the specification's
  metadata
* RAII for images, memory and other resources
* exceptions in place of status codes, where that is clearer
* a small logging facility

It is prerelease: the headers ship with the SDK, but the interfaces may still
change. See `Status`_ for what is not covered yet.

Requirements
------------

A C++17 compiler. Below C++20, the headers also need
`tcb-span <https://github.com/tcbrindle/span>`_ as a stand-in for
``std::span`` (see ``openfx/ofxSpan.h``); C++20 needs only the standard
library. The library is header-only, so there is nothing to build or link.

Using the bindings
------------------

From CMake, with ``add_subdirectory`` of the OpenFX source tree or of its
``openfx-cpp`` directory, or from the Conan package:

.. code-block:: cmake

   target_link_libraries(my-plugin PRIVATE OpenFX::openfx-cpp)

The target adds the include directories for ``openfx-cpp/include`` and the C
API headers in ``include/``, requires C++17, and links tcb-span if
``find_package(tcb-span)`` finds it. In the Conan package the headers are the
``openfx-cpp`` component, with the target ``openfx::openfx-cpp``. The recipe's
``with_tcb_span`` option (on by default) pulls in tcb-span; a C++20-only
consumer can turn it off.

Without CMake, put ``openfx-cpp/include`` and ``include/`` on the include path
and include what you need:

.. code-block:: cpp

   #include <openfx/plugin/ofxPluginBase.h>   // plugin side
   #include <openfx/host/ofxHost.h>           // host side

Layout
------

The headers are in three directories: one for plugins and hosts alike, one
for plugins only and one for hosts only. Each directory has its own namespace.

``openfx/`` (namespace ``openfx``), for plugins and hosts
    Property metadata (``ofxPropsMetadata.h``, ``ofxPropsBySet.h``); the
    type-safe ``PropertyAccessor`` (``ofxPropsAccess.h``); ``CStringView``,
    the string type returned by ``PropertyAccessor``'s getters
    (``ofxCStringView.h``); ``SuiteContainer`` (``ofxSuites.h``); pixel sizes,
    and views of an image's pixels (``ofxPixels.h``); an enum for each enum
    property's values, such as ``PixelDepth`` and ``Context``, generated from
    the metadata (``ofxEnums.h``); colour management styles and the native
    config's colourspaces (``ofxColourspaces.h``); exceptions; logging; status
    strings; rect, point and per-clip property-name helpers (``ofxMisc.h``);
    canonical and pixel coordinates, and rectangle arithmetic
    (``ofxCoords.h``); ``GuardedText``, a string copy whose memory can be made
    inaccessible, for test tools (``ofxGuardedText.h``); and the span shim.

``openfx/plugin/`` (namespace ``openfx::plugin``), for plugins only
    RAII ``Image`` and ``Clip`` wrappers for the image effect suite
    (``ofxImage.h``, ``ofxClip.h``); ``ImageEffect``, ``ActionArgs`` and
    ``ImageMemory`` for an effect handle (``ofxEffect.h``); ``ParamSet`` and
    a class per parameter type (``ofxParam.h``); wrappers for the message,
    progress, memory, multithread and timeline suites (``ofxMessage.h``,
    ``ofxProgress.h``, ``ofxMemory.h``, ``ofxMultiThread.h``,
    ``ofxTimeLine.h``); ``PixelProcessor``, which runs a kernel over a render
    window on the host's threads (``ofxProcessing.h``); ``Interact`` and the
    ``InteractPlugin`` dispatcher for overlays (``ofxInteract.h``), with ``Draw`` for the OFX 1.5 draw suite
    (``ofxDraw.h``); the ``ImageEffectPlugin`` action dispatcher, with
    ``PluginEntry`` and ``PluginEntries`` to export it (``ofxPluginBase.h``);
    and the generated accessor classes for each property set, in
    ``openfx::plugin::propsets``: getters for every property, and setters for
    the properties that the plugin writes.

``openfx/host/`` (namespace ``openfx::host``), for hosts only
    ``PropertySet``, a property store driven by the metadata, with an
    ``OfxPropertySuiteV1`` over it for plugins and another for the host's own
    use (``ofxPropertySet.h``); ``PluginBinary``,
    which loads a plugin binary or bundle and lists its plugins, and the
    standard plugin search paths (``ofxPluginBinary.h``); default memory,
    multithread, message, progress and timeline suites
    (``ofxDefaultSuites.h``); ``Host``, the ``OfxHost`` struct with its
    property set and suites (``ofxHost.h``); ``Plugin``, which drives one
    plugin through its main entry point (``ofxPlugin.h``); the effect model
    (parameters, clips, images, descriptors, and an abstract
    ``EffectInstance`` that sends the actions) with the image effect and
    parameter suites over it (``ofxEffect.h``); ``Strings``, which keeps the
    strings the suites return for as long as the chosen lifetime requires,
    where the choices are the lifetimes proposed in OpenFX issue #273
    (``ofxStringLifetime.h``); the overlay model
    (``InteractDescriptor``, ``InteractInstance``, and drivers for the draw,
    pen, key and focus actions) with the interact suite over it
    (``ofxInteract.h``); the abstract ``DrawContext``, which a host implements
    behind ``OfxDrawSuiteV1`` (``ofxDrawSuiteHost.h``); and the generated
    accessor classes in ``openfx::host::propsets``: getters for every property,
    and setters for the properties that the host writes.

Code in ``openfx/`` takes the suites it needs as arguments, so it works the
same in a plugin, with the host's suites, and in a host, with its own.
``plugin/`` and ``host/`` each have an ``ofxPropSetAccessors.h`` with the same
class names; the namespace tells them apart.

Four programs in the OpenFX tree use the bindings and serve as their tests:
``TestHost/`` (a command-line host built on the host side),
``Examples/TestProps/`` (a plugin that checks a host's property sets against
the metadata), ``Examples/CppGain/`` (a gain filter that uses only the
plugin-side wrappers and calls no suite directly) and
``openfx-cpp/examples/minimal-plugin/minimal.cpp``, the plugin below.

Writing a plugin
----------------

A plugin is one class and two exported functions. Derive from
``ImageEffectPlugin`` and override the actions you need. Each action is a
virtual function with typed arguments; the ones you don't override return
``kOfxStatReplyDefault``. Then pass the class to ``PluginEntry``, which builds
the ``OfxPlugin`` struct, routes the main entry point, and converts uncaught
exceptions to status codes. The two functions need no export specifier:
``ofxCore.h`` declares them with ``OfxExport``, so they are exported even with
hidden symbol visibility.

A minimal filter needs three actions:

``describe``
    Sets up the plugin's descriptor through ``effect.descriptor()``. Its
    setters (``setLabel``, ``setSupportedContexts``,
    ``setSupportedPixelDepths``, ``setSupportsTiles`` and so on) are generated
    from the property metadata. They take the property's type, and you can
    chain calls to them. A string setter takes a ``const char*``,
    ``CStringView``, ``std::string`` or ``std::string_view``. Set optional
    properties, such as the plugin description, through ``soft()`` (see
    `Missing properties`_). A list, such as the supported pixel depths, can
    also be built one value at a time with its ``append`` setter:
    ``appendSupportedPixelDepths(kOfxBitDepthHalf)``.

``describeInContext``
    Defines each clip with ``effect.defineClip(name)``, and each parameter
    through ``effect.params()``, which has a ``define`` function per parameter
    type (``defineDouble``, ``defineRGBA``, ``defineChoice``, ``definePage``
    ...). These also return objects with generated setters. A ``Menu``
    defines a StrChoice parameter if the host supports StrChoice, and a
    Choice parameter otherwise. Either way, it reads and sets the chosen
    option by its id.

``render``
    Reads its arguments with
    ``args.as<propsets::ImageEffectActionRender_InArgs>()``, gets parameter
    values with ``params.get<DoubleParam>(name).getValueAtTime(time)``, and
    gets images with ``effect.clip(name).getImage(time)``. ``Image`` releases
    itself, so an early ``return`` cannot leak an image.

Here is the complete plugin, a brightness filter on float RGBA images, from
``openfx-cpp/examples/minimal-plugin/minimal.cpp``:

.. literalinclude:: ../../../openfx-cpp/examples/minimal-plugin/minimal.cpp
   :language: cpp

The examples in this guide leave out the namespaces. ``minimal.cpp`` refers to
the plugin side through an alias, ``namespace ofx = openfx::plugin;``, as in
``ofx::ImageEffect``. A ``using namespace openfx::plugin;`` also works, but
then names such as ``Image`` and ``Clip`` clash with any of the plugin's own.

``Examples/CppGain/cppgain.cpp`` is a fuller version of the same plugin, with
every pixel depth, multithreading, progress reporting, abort checks, OFX 1.5
colour management and Metal render. It too calls no suite directly.

A plugin can also change its parameters' properties on an instance, typically
in ``instanceChanged``, to hide controls that don't apply or to change their
labels. A typed parameter's ``accessor()`` has the generated setters for its
type (``params.get<DoubleParam>(name).accessor().setDisplayMax(10.0)``), and
any parameter's ``common()`` has the setters that every parameter shares,
whatever its type: ``params.get<ParamBase>(name).common().setSecret(true)``.

Every generated accessor also has a getter for each property, so a plugin can
read back what it set. ``params.find<DoubleParam>(name)`` returns an empty
``std::optional`` if the set has no parameter of that name. A typed
parameter's ``getDefault()`` returns its default as the parameter's value
type, and ``resetToDefault()`` sets the value at the current time to the
default. The specification doesn't say whether a reset removes a parameter's
animation, so ``resetToDefault()`` leaves any keyframes; call
``deleteAllKeys()`` first to remove them.

A parameter's default and limits take its value type too:
``setDefaultValue``, ``setMin``, ``setMax``, ``setDisplayMin`` and
``setDisplayMax`` take an ``OfxRGBColourD`` for an RGB parameter, an
``OfxRGBAColourD`` for RGBA, an ``OfxPointD`` or ``OfxPointI`` for 2D, an
``Ofx3DPointD`` or ``Ofx3DPointI`` for 3D (``ofxMisc.h``, since the C API has
no 3D point), a ``bool`` for a Boolean, and any string for a string or
StrChoice parameter. A list of values works too:
``defineRGB("tint").setDefaultValue({1, 0.5, 0})``. ``getValue()`` and
``getDefault()`` return the same types.

Setters that set several properties at once are generated where the metadata
allows: ``setLabels(label, shortLabel, longLabel)`` on each descriptor that has
the three labels, and ``setRange(min, max)`` and ``setDisplayRange(min, max)`` on
each numeric parameter, which set every one of a 2D, 3D, RGB or RGBA
parameter's values. A page takes a parameter's accessor as well as its name:
``page.appendPageChild(params.defineDouble("gain"))``.

In ``getClipPreferences``, the out-args have a few properties for each clip,
and each property name includes the clip's name. ``ClipPreferencesOutArgs``
adds setters that take the clip's name, alongside the generated setters:
``out.as<ClipPreferencesOutArgs>().setClipComponents(kOfxImageEffectOutputClipName, kOfxImageComponentRGBA)``,
and likewise ``setClipDepth``, ``setClipPAR`` and
``setClipPreferredColourspaces``. An effect that may have no input connected
should set the components of its output clip. With no input to follow, a host
may offer the output no components at all.

``getRegionsOfInterest`` and ``getFramesNeeded`` give their results in the
same way, one property per input clip.
``RegionsOfInterestOutArgs::setClipRoI(clip, region)`` sets the region that
the effect needs of a clip, and
``FramesNeededOutArgs::setClipFrameRanges(clip, {{time - 1, time + 1}})`` sets
the ranges of frames that it needs. Like ``ClipPreferencesOutArgs``, both are
property set accessors, with ``props()`` and ``soft()``.

Render code works in pixels, while regions of definition and interest are
canonical. ``openfx/ofxCoords.h`` converts between the two with the render
scale and pixel aspect ratio: ``toPixel`` and ``toCanonical`` for points,
``toPixelEnclosing`` for a canonical rectangle, which it rounds outwards to
the pixels that cover it, and ``toCanonical`` for a pixel rectangle. It also
has ``intersection``, ``boundingBox`` and ``isEmpty`` for rectangles. These
treat empty rectangles as ``ofxsCoords.h`` in openfx-supportext does, so a
plugin ported from it keeps its behaviour: converting an empty rectangle, or
intersecting two rectangles that are apart, gives ``{0, 0, 0, 0}``, and two
rectangles that meet along an edge intersect in an empty rectangle on that
edge.

A plugin may change its tiles and GPU render support on an instance, typically
in ``instanceChanged``: ``effect.instance().setSupportsTiles(false)``. Until
it does, the instance has the values from the descriptor.

``hostProps()`` returns the host's own properties, such as
``hostProps().supportsOverlays()``. The plugin fetches the suites in the Load
action, so override ``load()`` to check what the host supports. ``setHost()``
isn't virtual.

A plugin that declares GPU render support calls ``renderDevice(in)`` in each
render to get the API the host has enabled (``RenderDevice::Api::Metal``,
``Cuda``, ``OpenCL``, ``OpenGL`` or ``Cpu``) and the host's command queue or
stream. Each image's ``data()`` is then that API's memory, such as an
``id<MTLBuffer>``. The properties that enable an API are optional, so
``renderDevice`` reads them softly and returns ``Cpu`` if the host sets none
of them. CppGain renders float RGBA on Metal this way.

A GPU support flag's setter also takes a bool:
``desc.setCudaRenderSupported(true)``. Only a bool converts; a string such as
``"false"`` is still the value itself. ``setOpenCLRenderSupported()`` declares
render with OpenCL buffers, which come in ``kOfxImagePropData``, and
``setOpenCLSupported()`` render with OpenCL images, which come in
``kOfxImageEffectPropOpenCLImage`` (``Image::openCLImage()``), where ``data()`` is
null.

Pixels and render loops
~~~~~~~~~~~~~~~~~~~~~~~

``Image::pixels()`` reads the properties that address an image's pixels once
and returns a ``PixelView``, so render threads make no suite calls.
``view.at(x, y)`` is the address of a pixel, or null outside the image's bounds,
as Support's ``getPixelAddress``. ``view.as<float, 4>()`` gives a
``TypedPixelView<float, 4>``, which checks once that the image holds float RGBA
pixels and then addresses them with no checks: ``row(y)`` and ``pixel(x, y)``. A
missing image gives an empty view, whose ``at()`` is null everywhere.

``PixelProcessor`` (``ofxProcessing.h``) runs a kernel over a render window on the
host's threads, as Support's ``ImageProcessor`` does, without a class per
kernel. The first image is the destination, and the rest are sources:

.. code-block:: cpp

   const PixelView dst = dstImage.pixels(), src = srcImage.pixels();
   const bool finished = PixelProcessor(suites(), effect).forEachPixel<float, 4>(
       window,
       [=](float* out, const float* in) {
         for (int c = 0; c < 4; ++c) out[c] = in ? in[c] * gain : 0.0f;
       },
       dst, src);

* The kernel gets a pointer to each image's pixel, and the pixel's ``x`` and
  ``y`` first if it takes them. A source pointer is null where the source has
  no pixel, as ``getPixelAddress`` returns null outside an image.
* ``forEachRow()`` calls a kernel once per run of a row instead, with the run's
  start, length and first pixel in each image, for a kernel with its own loop.
* Images of different types go in as ``TypedPixelView`` objects:
  ``forEachPixel(window, op, dst.as<float, 4>(), mask.as<const float, 1>())``.
* The window is clipped to the destination's bounds. Rows are split into bands
  as Support splits them, about one thread per 4096 pixels up to the CPU
  count, and a single band runs on the calling thread. ``setMaxThreads()`` and
  ``setMinPixelsPerThread()`` change the split.
* With the effect, the processor checks for abort once per row and returns
  false once the host asks it to stop. The result is ``[[nodiscard]]``, so
  that a render can't miss that it stopped early.

The kernel is a template parameter, so it is inlined into the loop over each
row, and each row is split into runs in which every source is present or
absent throughout, so a test of a source pointer costs nothing. That loop
steps a pointer through each image by a constant number of channels, which
lets the compiler vectorize it: single-threaded, a gain or a blend runs as
fast as a hand-written loop. Capture the kernel's parameters by value. Each
thread runs a copy of the kernel, so it can't be mutable, and a large table
should be captured by reference.

``multiThreadRows(suites, window, fn)`` (``ofxMultiThread.h``) makes the same
split for code that runs its own loops, calling ``fn(band)`` for each band.
Without the multithread suite, ``multiThread()`` and ``multiThreadRows()`` run
on the calling thread, and ``numCPUs()`` returns 1.

One contiguous band per thread, the default, suits a kernel that costs about
the same on every row, such as a gain or a blend. When the cost varies from row
to row, as for a blur whose radius grows across the image or a kernel that
skips empty rows, the thread with the costliest band finishes last while the
others wait. ``setRowsPerChunk(k)`` then has each thread take the next ``k``
rows, again and again until none are left, so that the threads finish within
about a chunk of each other. The thread count is still ``rowBandCount()``'s,
or the number of chunks if that is smaller, and the abort checks, the
exceptions and the inlined loops are the same as with bands.
``multiThreadRows()`` takes the setting in a ``RowSplit``, along with
``minPixelsPerThread`` and ``maxThreads``:

.. code-block:: cpp

   const bool finished = PixelProcessor(suites(), effect)
                             .setRowsPerChunk(8)
                             .forEachPixel<float, 4>(window, kernel, dst, src);

   RowSplit split;
   split.rowsPerChunk = 8;
   multiThreadRows(suites(), window, [&](const OfxRectI& rows) { blurRows(rows); },
                   split);

Start with 8 rows. In a benchmark on 1920x1080 and 3840x2160 float RGBA
images over 10 threads, chunks of 1 to 16 rows ran kernels whose cost per row
grows linearly or quadratically with y 1.6 to 2 times as fast as bands. Chunks
of 32 or 64 rows gave back part of that gain, since the threads finish up to
a chunk apart, and there the last chunks held the costliest rows. On a
uniform gain, chunks of 4 to 64 rows ran up to 10% faster than bands, on a
CPU whose cores run at two speeds, while single rows were 5 to 13% slower.

By default the bands run on the host's threads, through the multithread
suite. ``setExecutor(exec)`` runs a processor's bands with another executor,
and ``multiThreadRows(exec, suites, window, fn)`` does the same for
``multiThreadRows()``. An executor is any callable ``exec(nBands, band)`` that
calls ``band(index, count)`` for each index in ``[0, count)``, where count is
nBands or fewer, returns once every band has returned, and rethrows a band's
exception once no band is still running. ``HostExecutor(suites)`` is the
default, and ``InlineExecutor`` runs the bands one after another on the
calling thread. The executor changes neither the split into bands nor the
abort checks, and the kernel's loops stay inlined: the executor gets the band
through one indirect call per band. A single band always runs on the calling
thread.

Prefer the host's threads. The host knows what else it is running: when it
renders several frames at once, or other effects alongside this one, it can
share its threads among them, whereas a private pool assumes that it has every
CPU, and several such pools, or one pool used by several render threads,
oversubscribe the machine. A private pool may pay off where a host's
multithread suite starts new threads for every call, which can cost a hundred
microseconds or more a call, against tens for a pool. That matters when a
render calls the processor many times on small windows, and much less for
large windows. For a small window, one thread (``setMaxThreads(1)``) is
often faster than any of them.

A plugin's own pool needs only a few lines to become an executor. With a pool
whose ``submit(task)`` returns a ``std::future<void>``, this runs band 0 on the
calling thread and the rest on the pool, and waits for every band even after
one throws, since the bands refer to the caller's stack:

.. code-block:: cpp

   const auto onPool = [&pool](unsigned n, const auto& band) {
     std::vector<std::future<void>> rest;
     for (unsigned i = 1; i < n; ++i)
       rest.push_back(pool.submit([&band, i, n] { band(i, n); }));
     std::exception_ptr error;
     try {
       band(0, n);
     } catch (...) {
       error = std::current_exception();
     }
     for (std::future<void>& done : rest) {
       try {
         done.get();
       } catch (...) {
         if (!error)
           error = std::current_exception();
       }
     }
     if (error)
       std::rethrow_exception(error);
   };
   const bool finished = PixelProcessor(suites(), effect)
                             .setExecutor(onPool)
                             .forEachPixel<float, 4>(window, kernel, dst, src);

Don't use it from one of the pool's own threads: a task that waits for tasks
queued behind it can leave the pool with no thread free to run them.

Per-instance state
~~~~~~~~~~~~~~~~~~

``ImageEffectPluginWithState<State>`` is an ``ImageEffectPlugin`` whose instances
each keep a ``State``. The dispatcher makes it before ``createInstance()``, from
the ``ImageEffect`` if ``State`` has such a constructor, keeps it in
``kOfxPropInstanceData``, and deletes it after ``destroyInstance()``, or when
``createInstance()`` fails. ``state(effect)`` returns it, and throws on a
descriptor, which has none:

.. code-block:: cpp

   struct Cache { std::vector<float> table; };

   class Lookup : public ImageEffectPluginWithState<Cache> {
     OfxStatus render(ImageEffect& effect, ActionArgs& in) override {
       const std::vector<float>& table = state(effect).table;
       ...

A host may run several actions on one instance at once, render in
particular, so state that changes after ``createInstance()`` needs its own
locking.

Parameter and clip changes
~~~~~~~~~~~~~~~~~~~~~~~~~~

Unless a plugin overrides ``instanceChanged()``, InstanceChanged goes to
``changedParam(effect, name, in)`` or ``changedClip(effect, name, in)``, as in
Support. The name is a copy, so a hook may make any suite call and still use
it. ``in`` is the action's arguments, from which a hook reads the time, the
reason and the render scale: ``in.time()``, ``in.changeReasonEnum()`` (a
``ChangeReason``: ``UserEdited``, ``PluginEdited`` or ``Time``, or empty for a
reason the specification doesn't list) and ``in.renderScale()``.

.. code-block:: cpp

   OfxStatus changedParam(ImageEffect& effect, const std::string& name,
                          const propsets::ActionInstanceChanged_InArgs& in) override {
     if (name != "mode")
       return kOfxStatReplyDefault;
     showControlsFor(effect.params(), in.time());
     return kOfxStatOK;
   }

The hooks get the strict accessor, since the specification requires every
InstanceChanged in-arg, so reading one that a host leaves out throws. A plugin
that tolerates such a host reads through ``in.soft()`` (see
`Missing properties`_):

.. code-block:: cpp

   ChangeReason reason = in.soft().changeReasonEnum().value_or(ChangeReason::UserEdited);

A property whose values are strings that the specification lists, such as
the context, an image's field or a pixel depth, also has an enum getter:
``contextEnum()``, ``fieldEnum()``, ``fieldToRenderEnum()``, ``fieldOrderEnum()``,
``changeReasonEnum()``, ``depthEnum()``, ``componentsEnum()``,
``preMultiplicationEnum()`` and the like. A list of such values has one that
returns a ``std::vector`` of the enums, such as ``supportedPixelDepthsEnums()``,
which leaves out any value the enum doesn't cover. An enum holds no host
string, so it stays valid after the next suite call. The enums and their
conversions to and from the property values, such as ``pixelDepthName()`` and
``pixelDepthFromName()``, are generated in ``ofxEnums.h``, and each getter
returns an empty ``std::optional`` for a value the enum doesn't cover. The
flags whose values are "false" and "true" have no enum; their setters also
take a bool.

Several plugins, and a main entry of your own
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

For a binary with several plugins, ``PluginEntries`` implements the two
exported functions, with the plugins in the order listed. Each class gets its
own instance, ``setHost`` and main entry, as with ``PluginEntry``:

.. code-block:: cpp

   using Entries = PluginEntries<Blur, Sharpen, Gain>;
   int OfxGetNumberOfPlugins(void) { return Entries::numberOfPlugins(); }
   OfxPlugin* OfxGetPlugin(int nth) { return Entries::get(nth); }

``PluginEntries`` builds each plugin's ``OfxPlugin`` struct from the class's
``kIdentifier`` and version, and constructs the plugin itself, so each class
must be complete where ``PluginEntries`` lists it: include the headers that
define the classes, not just declare them. A bundle can keep each plugin in a
file of its own and list them all in one file that defines the two exported
functions.

To port a C plugin one action at a time, keep your own main entry and pass the
ported actions to ``dispatch()``. ``dispatch()`` fetches the suites in the
Load action, so if your main entry handles Load itself, call the plugin's
``fetchSuites(host)`` there. ``fetchSuites()`` returns
``kOfxStatErrMissingHostFeature`` if the host lacks a required suite.

.. code-block:: cpp

   OfxStatus mainEntry(const char* action, const void* handle,
                       OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
     if (std::strcmp(action, kOfxActionLoad) == 0)
       return gPlugin.fetchSuites(gHost);
     if (std::strcmp(action, kOfxActionDescribe) == 0)
       return gPlugin.dispatch(action, handle, inArgs, outArgs);
     return legacyMainEntry(action, handle, inArgs, outArgs);
   }

Actions without their own virtual, such as the OpenGL context actions or a
host's own actions, go to ``otherAction(action, handle, inArgs, outArgs)``
unchanged. By default it returns ``kOfxStatReplyDefault``.

Overlays
~~~~~~~~

``InteractPlugin`` does for an overlay what ``ImageEffectPlugin`` does for an
effect. It has a virtual for each interact action (``describe``,
``createInstance``, ``destroyInstance``, ``draw``, ``penDown``, ``penMotion``,
``penUp``, ``keyDown``, ``keyUp``, ``keyRepeat``, ``gainFocus``,
``loseFocus``), and ``otherAction()`` for the rest. Each virtual gets an
``Interact``; ``draw`` and the event actions also get the action's
``ActionArgs``. ``Draw`` wraps the OFX 1.5 draw suite.

The host calls an overlay's entry point with only the interact handle, so the
overlay object keeps its own copy of the suites. ``entryPoint(suites)`` stores
the suites in ``instance()``, the object that receives the entry point's
actions, and returns the entry point to set on the effect descriptor. If you
set ``mainEntry`` on the descriptor yourself, or dispatch to your own overlay
objects, give each object its suites with ``setSuites(suites)``. An overlay
object without suites returns ``kOfxStatErrMissingHostFeature`` for every
action that has its own virtual function.

.. code-block:: cpp

   class Crosshair : public InteractPlugin<Crosshair> {
    protected:
     OfxStatus createInstance(Interact& interact) override {
       interact.slaveToParams({"centre", "size"});
       return kOfxStatOK;
     }
     OfxStatus draw(Interact& interact, ActionArgs& in) override {
       Draw draw(in, suites());
       draw.setColour(draw.getColour(kOfxStandardColourOverlayActive));
       draw.drawLine({0, 0}, {100, 100});
       return kOfxStatOK;
     }
   };

   // in the effect's describe():
   effect.descriptor().setOverlayInteractV2(Crosshair::entryPoint(suites));

``Interact::slaveToParam(name)`` appends a parameter to
``kOfxInteractPropSlaveToParam``, and ``slaveToParams({...})`` appends
several. The host redraws the overlay when any of those parameters changes.
``Interact::effect()`` returns the overlay's effect, which gives access to the
effect's parameters and clips.

An overlay that keeps state between actions gives its type as a second
template argument, ``InteractPlugin<Crosshair, State>``. As for an effect's
state, the dispatcher makes a ``State`` for each interact instance before
``createInstance()``, from the ``Interact`` if ``State`` has such a constructor, and
deletes it after ``destroyInstance()``. ``state(interact)`` returns it. The pen
actions' arguments all have the type ``PenArgs``, and the key actions'
arguments ``KeyArgs``, so one function can serve ``penDown``, ``penMotion`` and
``penUp``.

An effect sometimes changes what its overlays show other than through a
parameter they are slaved to, for example in ``changedClip()``. The dispatcher
keeps track of the live interact instances of each effect instance, so effect
code can ask the host to redraw them all, from any thread:
``Crosshair::instance().redrawOverlays(effect.handle())``. ``interactsOf(effect)``
lists them.

The same class works for an OpenGL (V1) overlay, set with
``setOverlayInteractV1()``, and for a parameter's custom interact, set with the
parameter's ``setInteractV1()``. Only the drawing differs: a V1 overlay draws
with OpenGL calls of its own rather than ``Draw``. The entry point dispatches
to the class's single ``instance()``, so each parameter interact is a class of
its own. A class template makes one class per parameter:

.. code-block:: cpp

   template <const char* Param>
   class Swatch : public InteractPlugin<Swatch<Param>> { ... };

   inline constexpr char kTint[] = "tint";
   params.defineRGB(kTint).setInteractV1(Swatch<kTint>::entryPoint(suites()));

What the host reports
~~~~~~~~~~~~~~~~~~~~~

The wrappers turn each status the host returns into a result or an
exception, as the specification says. In particular:

* ``effect.clip(name)``, or constructing a ``Clip`` by name, throws
  ``ClipNotFoundException`` if there is no such clip. ``defineClip()`` throws
  ``OfxException`` if it fails. Both exceptions carry the host's status.
* ``Clip::getImage()`` returns an empty ``Image`` if the host returns
  ``kOfxStatFailed``, which means the clip has no image at that time; treat
  the missing image as transparent black. Any other failure throws
  ``ImageNotFoundException``. Test ``if (image)`` before using the image.
* ``params.get<DoubleParam>(name)`` and the typed parameter constructors throw
  ``OfxException`` with ``kOfxStatErrValue`` if the parameter is of another
  type.
* ``Progress::update()`` returns true, meaning keep going, only when the host
  returns ``kOfxStatOK`` or ``kOfxStatReplyYes``. When it returns false,
  ``lastStatus()`` distinguishes a user cancel (``kOfxStatReplyNo``) from an
  error.
* An action that throws returns the exception's status to the host (see
  `Exceptions and the C boundary`_).

Mixing the wrappers with C calls
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A plugin can mix the wrappers and raw C calls freely, in either direction.

**From a wrapper to C.** Every wrapper gives access to its C handle:
``handle()`` on ``ImageEffect``, ``ActionArgs``, ``Clip``, ``Image``,
``ImageMemory``, ``ParamSet``, the typed parameters, ``Interact``, ``Draw``,
``Mutex`` and ``PropertyAccessor``; ``propertySetHandle()`` on ``Clip`` and
the parameters; and ``data()`` on ``Memory``. The wrappers also give the
suites they use: ``ImageEffect::effectSuite()``, ``propertySuite()`` and
``paramSuite()``, ``ParamSet::suite()`` and ``PropertyAccessor::suite()``.

.. code-block:: cpp

   OfxStatus render(ImageEffect& effect, ActionArgs& args) override {
     const OfxTime time = args.as<propsets::ImageEffectActionRender_InArgs>().time();
     const OfxRectD rod =
         effect.clip(kOfxImageEffectSimpleSourceClipName).regionOfDefinition(time);
     return legacyRender(effect.handle(), args.handle(), &rod);  // a C function
   }

**From C to a wrapper.** The non-owning wrappers wrap a handle your C code
already has, and don't release it: ``ImageEffect``, ``ActionArgs``, ``Clip``,
``ParamSet``, the typed parameters, ``Interact``, ``Draw``,
``PropertyAccessor`` and the generated ``propsets`` classes. Each takes its
suites as a ``SuiteContainer`` or as raw suite pointers, so a plugin that
keeps its suites in globals doesn't need a container:

.. code-block:: cpp

   ImageEffect effect(handle, gEffectSuite, gPropSuite, gParamSuite);
   ParamSet params(handle, gEffectSuite, gParamSuite, gPropSuite);
   DoubleParam gain(params.handle(), "gain", gParamSuite, gPropSuite);
   Interact overlay(interactHandle, gInteractSuite, gPropSuite);
   propsets::ClipInstance clipProps(clipPropSet, gPropSuite);

You can leave out the parameter suite for ``ImageEffect`` if you don't call
``params()``, and the image effect and parameter suites for ``Interact`` if
you don't call ``effect()``.

An owning wrapper releases its resource when it is destroyed. To adopt a
resource your C code acquired, construct the wrapper from the C handle and the
raw suite pointer. ``release()`` hands the resource back to C code, like
``std::unique_ptr::release``: it returns the handle and leaves the wrapper
empty. ``reset()`` releases the resource early.

.. list-table::
   :header-rows: 1

   * - Wrapper
     - Adopts with
     - On destruction
     - ``release()`` returns
   * - ``Image``
     - ``Image(image, effectSuite, propertySuite)``
     - ``clipReleaseImage``
     - the image's property set
   * - ``ImageMemory``
     - ``ImageMemory(memory, effectSuite, locked)``
     - ``imageMemoryUnlock`` if locked, then ``imageMemoryFree``
     - the memory handle, still locked if it was
   * - ``Memory``
     - ``Memory(data, bytes, memorySuite)``
     - ``memoryFree``
     - the block
   * - ``Mutex``
     - ``Mutex(mutex, threadSuite)``
     - ``mutexDestroy``
     - the mutex
   * - ``Progress``
     - ``Progress::adoptStarted(effect, progressSuite)``
     - ``progressEnd``
     - the effect, or null if there is no display
   * - ``ParamSet::EditScope``
     - ``EditScope::adoptBegun(paramSet, paramSuite)``
     - ``paramEditEnd``
     - the parameter set, or null if there is no edit

.. code-block:: cpp

   OfxPropertySetHandle raw = nullptr;
   if (gEffectSuite->clipGetImage(clip, time, nullptr, &raw) == kOfxStatOK) {
     Image image(raw, gEffectSuite, gPropSuite);  // released when out of scope
     if (keepForC)
       gHeldImage = image.release();              // C code now owns the image
   }

**Calling the suite directly.** ``PropertyAccessor`` can reach any property by
name. ``getRaw`` and ``setRaw`` read and write one value, and ``findRaw``
reads a property that may be missing. ``getRawN`` and ``setRawN`` read and
write several values (like ``propGetIntN``), and ``setAllRaw`` sets all of a
property's values, as ``setAll<id>()`` does. There are also
``getDimensionRaw``, ``reset`` (``propReset``) and ``exists``. For anything
else, ``suite()`` and ``handle()`` return the suite and the property set:

.. code-block:: cpp

   PropertyAccessor& props = effect.props();
   double matrix[9] = {};
   props.getRawN("com.example.Matrix", 9, matrix);
   props.setRaw("com.example.Pass", 2);
   int n = 0;
   props.suite()->propGetDimension(props.handle(), kOfxImageEffectPropSupportedContexts, &n);

`Exceptions and the C boundary`_ covers what happens when a wrapper throws
inside a C call.

Porting a Support plugin
~~~~~~~~~~~~~~~~~~~~~~~~

Most of the Support library has a direct counterpart:

.. list-table::
   :header-rows: 1

   * - Support
     - openfx-cpp
   * - ``OFX::ImageEffect`` subclass, factory and ``getPluginIDs``
     - ``ImageEffectPlugin`` subclass and ``PluginEntry`` or ``PluginEntries``
   * - ``desc.setLabels(label, short, long)``
     - ``setLabels(label, short, long)``
   * - ``desc.addSupportedContext(c)``
     - ``setSupportedContexts({...})`` or ``appendSupportedContexts(c)``
   * - ``desc.addSupportedBitDepth(d)``
     - ``setSupportedPixelDepths({...})`` or ``appendSupportedPixelDepths(d)``
   * - ``desc.setRenderTwiceAlways(b)``
     - ``setFieldRenderTwiceAlways(b)``
   * - ``desc.defineDoubleParam(name)``
     - ``effect.params().defineDouble(name)``
   * - ``param->setRange(min, max)``, ``setDisplayRange``
     - ``setRange(min, max)``, ``setDisplayRange(min, max)``
   * - ``page->addChild(*param)``
     - ``page.appendPageChild(param)``
   * - ``fetchClip(name)``
     - ``effect.clip(name)``
   * - ``fetchDoubleParam(name)``
     - ``params.get<DoubleParam>(name)``
   * - ``clip->fetchImage(time)``
     - ``clip.getImage(time)``
   * - ``clip->getFrameRange()``
     - ``clip.frameRange()``
   * - ``image->getPixelAddress(x, y)``
     - ``image.pixels().at(x, y)``
   * - ``ImageProcessor`` and a processor class per kernel
     - ``PixelProcessor`` and a lambda
   * - ``getContext()``
     - ``effect.instance().contextEnum()``
   * - ``changedParam(args, name)``, ``changedClip(args, name)``
     - ``changedParam(effect, name, in)``, ``changedClip(effect, name, in)``
   * - ``redrawOverlays()``
     - ``Overlay::instance().redrawOverlays(effect.handle())``
   * - ``OverlayInteract`` and ``DefaultEffectOverlayDescriptor``
     - ``InteractPlugin`` and ``setOverlayInteractV1()`` or ``V2()``
   * - ``abort()``
     - ``effect.abort()``, or the processor's own check

A ported plugin behaves as the original, but a host that logs the actions and
suite calls shows two differences:

* An action that the plugin doesn't implement returns ``kOfxStatReplyDefault``,
  as the specification requires. Support returns ``kOfxStatOK`` for some
  actions whatever the plugin does, such as Load, CreateInstance and
  DestroyInstance.
* The plugin fetches every standard suite that the host has in the Load
  action, including some that Support doesn't fetch, such as the draw and
  dialog suites.

Writing a host
--------------

The host side is a set of building blocks you can use separately: a property
store with the property suite, plugin loading, the image effect model with the
image effect and parameter suites, overlays with the interact and draw suites,
and the generic suites. Each object is what its C handle points to, and each
suite is a plain C struct, so you can replace any block with your own (see
`Taking the host side apart`_) and call C anywhere. Policy, such as pixel
storage, format negotiation, threading (see `Threads`_) and the UI, stays
with the host.
``TestHost/`` in the OpenFX tree is a complete example; its ``README.md`` and
``DESIGN.md`` explain its design.

A host that uses all the blocks provides five things:

1. **A** ``Host``. Derive from ``openfx::host::Host``. Fill in its property
   set through the generated ``accessor()`` (``setName``, ``setLabel``,
   ``setSupportedPixelDepths``, ``setSupportedContexts``, the GPU support
   flags, the colour management style), and register the suites it offers:
   ``PropertySet::suite()``, ``effectSuite()``, ``paramSuite()``,
   ``interactSuite()`` and ``drawSuite()`` for overlays, and
   ``addDefaultSuites(suites())`` for memory, multithread, message, progress
   and timeline. Pass ``host.ofx()`` to the plugin's ``setHost``.
2. **Plugin loading.** ``PluginBinary::load(path)`` loads a ``.ofx.bundle``
   directory, a bare ``.ofx`` binary or a directory of bundles, and lists the
   plugins in each. ``standardPluginPaths()`` returns the standard search
   paths. Wrap a plugin in ``openfx::host::Plugin`` to drive it through
   ``setHost``, Load, Describe and DescribeInContext.
3. **An** ``EffectInstance`` **subclass.** Implement three pure virtuals:
   ``clipProperties()``, which returns the format and timing the host chooses
   for a clip; ``fetchImage()``, which returns a clip's image at a time and
   over a region; and ``releaseImage()``. Override ``makeClip()`` if your
   clips carry storage, and ``abort()`` and ``clipRegionOfDefinition()`` if
   you need them. ``openfx::host`` provides the descriptors, the parameters
   and their animation, and the actions with their argument property sets.
4. **Image storage.** Derive from ``openfx::host::Image``, attach the pixel
   buffer, and set the image properties with the generated
   ``openfx::host::propsets::Image`` setters (``setData``, ``setBounds``,
   ``setRowBytes``, ``setRegionOfDefinition``, ``setRenderScale`` and so on).
   ``fetchImage()`` returns the image with its ``clip`` member set.
5. **The render sequence.** The host decides what to call and when:
   GetRegionOfDefinition, GetRegionsOfInterest, GetFramesNeeded, IsIdentity,
   BeginSequenceRender, Render per tile, EndSequenceRender. ``EffectInstance``
   has a driver function for each action, which builds the arguments, sends
   the action and reads back the results.

Driving the actions
~~~~~~~~~~~~~~~~~~~

``Plugin::load(OfxHost*)`` calls ``setHost`` and then the Load action, once.
``load(Host&)`` passes ``host.ofx()``. Call ``describe()`` and
``describeInContext()`` after ``load()``.

How the drivers handle the status the plugin returns:

* The drivers that return a result (``regionOfDefinition()``,
  ``getRegionsOfInterest()``, ``getFramesNeeded()``, ``getTimeDomain()``,
  ``getOutputColourspace()`` and ``queryClipPreferences()``) return what the
  plugin wrote on ``kOfxStatOK``, and the specification's default on
  ``kOfxStatReplyDefault``. A value the plugin leaves unset also comes back as
  the specification's default, where the specification gives one. Any other
  status throws ``OfxException``, whose ``code()`` is the status.
* ``isIdentity(time, window, renderScale, field)`` returns an ``Identity``
  with the plugin's ``status`` and, on ``kOfxStatOK``, the ``clip`` and
  ``time`` to copy from. ``Identity::isIdentity()`` is true when there is a
  clip to copy. ``kOfxStatReplyDefault`` means render; any other status is an
  error, so the host should not render either.
* ``Plugin::load()``, ``describe()``, ``describeInContext()``,
  ``EffectInstance::create()`` and ``describeOverlay()`` throw
  ``OfxException`` if the plugin fails, since nothing else can proceed.
* Every other driver returns the status. ``paramChanged()`` always sends
  BeginInstanceChanged, InstanceChanged and EndInstanceChanged, and returns
  the first failure, or else InstanceChanged's status.

``actionSucceeded(status)`` is true for ``kOfxStatOK`` and
``kOfxStatReplyDefault``. ``requireSuccess(status, what)`` throws
``OfxException`` for any other status.

``regionOfDefinition(time, renderScale)`` passes the render scale that the
host will use (``{1, 1}`` by default) and returns the region in canonical
coordinates. During that call ``regionOfDefinitionInFlight()`` is true, and the
default ``clipRegionOfDefinition()`` returns no region for the output clip
instead of asking the plugin again.

GetClipPreferences takes two steps. ``queryClipPreferences()`` returns the
plugin's preferences as a ``ClipPreferences`` (a ``ClipPreference`` per clip,
the output premultiplication if the plugin changed it, the timing, the
frame-varying flag and the raw ``outArgs``), or nothing if the plugin returned
the default. It does not apply them. ``applyClipPreferences()`` applies them to
the clips and returns whether anything changed. In between, the host can change
any preference that it doesn't support. ``getClipPreferences()`` does both
steps.

.. code-block:: cpp

   if (auto answer = instance.queryClipPreferences()) {
     if (!supportsMultipleClipDepths)
       for (auto& [name, clip] : answer->clips)
         clip.depth = openfx::PixelDepth::Float;
     instance.applyClipPreferences(*answer);
   }

Every action an ``EffectInstance`` sends goes through ``action()``, which
calls ``beforeAction(action, inArgs, outArgs)`` first and ``afterAction(action,
inArgs, outArgs, status)`` after. Both get the argument sets the driver built,
or null if the action has none. Override ``beforeAction()`` to add properties
the driver doesn't set, such as your own or ``kOfxImageEffectPropCudaStream``
on Render, or to ``define()`` your own out-args for the plugin to write.
Override ``afterAction()`` to read out-args the driver ignores. ``action()``
also tracks successful CreateInstance and DestroyInstance actions, so the
destructor sends DestroyInstance only for an instance that was created and not
yet destroyed. ``InteractInstance`` has the same two hooks.

.. code-block:: cpp

   class MyInstance : public openfx::host::EffectInstance {
     // ...
    protected:
     void beforeAction(const char* action, openfx::host::PropertySet* inArgs,
                       openfx::host::PropertySet*) override {
       if (std::string_view(action) == kOfxImageEffectActionRender)
         inArgs->set(kOfxImageEffectPropCudaStream, 0, cudaStream_);
     }
   };

``EffectBase::currentTime()`` returns the time that ``paramGetValue`` and
``paramSetValue`` use for the effect's parameters. It returns the default
timeline's current time; a host with a time per viewer or per instance can
override it. ``EffectBase::paramSetHandle()`` returns the parameter set that
``getParamSet`` gives the plugin. The table in `Taking the host side apart`_
says what else to change if you override either function.

What the suites return
~~~~~~~~~~~~~~~~~~~~~~

The suites in ``openfx::host`` return these statuses for bad calls:

* A call with a null handle, or a null pointer for a required return value,
  returns ``kOfxStatErrBadHandle``. A ``propSet*N`` call with a null value
  array returns ``kOfxStatErrValue``.
* The property suite returns ``kOfxStatErrUnknown`` for reading a property
  the set doesn't have, and for writing a property that is neither in the set
  (or its parent) nor in the metadata. A set created from the metadata
  doesn't have an optional property without a default until someone writes
  it. A value of the wrong type returns ``kOfxStatErrValue``, and an index
  out of range ``kOfxStatErrBadIndex``.
  These rules don't apply to host code: ``PropertySet::define()`` and
  ``set()`` create any property they are given. To let a plugin write one of
  the host's own properties, ``define()`` the property first.
* ``paramDefine`` returns ``kOfxStatErrUnknown`` for an unknown parameter type
  and ``kOfxStatErrExists`` for a name already defined.
* ``multiThread`` returns ``kOfxStatErrExists`` if called from one of its own
  threads, and ``kOfxStatFailed`` if the thread function throws.
* ``clipGetImage`` and ``clipGetRegionOfDefinition`` return
  ``kOfxStatFailed`` when there is no image or region to return.
* Draw suite calls return ``kOfxStatFailed`` outside a Draw action, and
  ``kOfxStatErrValue`` for an unknown primitive.

The strings that the property and parameter suites return stay valid for the
lifetime set by ``Strings::setLifetime()``. The choices are the lifetimes
proposed in OpenFX issue #273 (``ofxStringLifetime.h``). The default,
``StringLifetime::Storage``, returns a property's string as a pointer into the
host's own storage, valid until the value changes, and a parameter's string
as a per-thread copy. Under the strict lifetimes, which are for testing
plugins, each string is a copy that faults if read after it expires. Under
every lifetime, the strings of the host's own property set stay valid from
load to unload, so a host must not change them while a plugin is loaded.

The default multithread suite runs a call's thread functions on a pool of
threads that it keeps from one call to the next. The calling thread runs
thread function 0, and each of the others has a pool thread of its own from
the start, so every thread function runs at once and they may wait for each
other. When too few pool threads are idle, a call starts more, so the pool
grows to the most thread functions that have run at once, and several host
threads can call at once. Since thread function 0 runs on the calling thread,
which is the render thread, a plugin must not hold a lock during render that
its thread functions need. Each thread function is an entry call for the
string lifetimes. ``setMultiThreadMode(MultiThreadMode::Spawn)`` instead starts new
threads for each call, thread function 0 included, and joins them before it
returns, which helps catch a plugin that holds such a lock.
The pool's threads are joined when the program exits, except on Windows,
where the pool is never destroyed: if the suites are built into a DLL, its
static destructors run under the loader lock, where joining a thread
deadlocks. A host that unloads such a DLL calls ``stopThreadPool()`` first.

Threads
~~~~~~~

``PropertySet`` and ``Param`` have no locks. Reading them changes nothing in
them: the property suite's getters and ``propGetDimension``, and the
parameter suite's ``paramGetHandle``, ``paramGetValue``,
``paramGetValueAtTime``, ``paramGetDerivative``, ``paramGetIntegral`` and the
key queries, only look up stored values. A string value is handed out as a
pointer into the set, as a copy for the calling thread, or, under a strict
lifetime, as a copy that ``Strings`` tracks. So several threads may read the
same property set or parameter at once, as long as nothing changes it
meanwhile. The host must serialize each change, whether a plugin's set call
or its own, with every read of the same set or parameter. An instance's
property sets read through to its descriptor's for any property they don't
hold, so a change to a descriptor's property is a change to every instance
of it. ``paramGetValue`` reads ``EffectBase::currentTime()``, so an override
of that function must be safe to call from any thread, as the default, which
reads an atomic, is. In practice, a host doesn't change parameters or
instance properties while a render, or its thread functions, can read them.

The specification lets a host call only these actions on a render thread:
BeginSequenceRender, Render, EndSequenceRender, IsIdentity, GetFramesNeeded,
GetRegionOfDefinition and GetRegionsOfInterest (see :doc:`Thread and
Recursion Safety <../Reference/ofxThreadSafety>`). In them a plugin reads
parameters with ``paramGetValueAtTime``, not ``paramGetValue``, and it
changes a parameter's value or keys only in InstanceChanged or, for some of
the calls, in an interact action; the note on each function in
``ofxParam.h`` says which. The argument sets that the drivers build belong to
one call, so a plugin's writes to its outArgs need no lock. A host that does
change values on its main thread during a render has two ways, which the
specification describes: lock each suite call, so that a write waits for
reads and reads wait for a write but not for each other, or render a separate
instance that follows the one the user edits, as many hosts do. Since each
suite is a plain C struct, a host can add the lock by wrapping the suites it
registers.

The string-lifetime tracking (``Strings``) and the default multithread suite
do their own locking, so neither needs the host's.

Taking the host side apart
~~~~~~~~~~~~~~~~~~~~~~~~~~

Each piece of ``openfx/host/`` is its own header, and a host can use any of
them. The table shows what each piece needs from the others, and what a host
must provide if it replaces that piece:

.. list-table::
   :header-rows: 1
   :widths: 20 25 55

   * - Piece
     - Needs
     - A host that replaces it provides
   * - ``PropertySet`` (``ofxPropertySet.h``)
     - The generated metadata only.
     - Its own ``OfxPropertySuiteV1``. The other pieces keep their properties
       in ``PropertySet``\ s, so this suite must pass handles it didn't
       create on to ``PropertySet::suite()``.
   * - The default suites (``ofxDefaultSuites.h``)
     - ``SuiteContainer``, to register them.
     - Its own suite with the same name and version, registered instead of or
       after ``addDefaultSuites()``. Only the timeline is used elsewhere (see
       below).
   * - ``Host`` (``ofxHost.h``)
     - ``PropertySet``, ``SuiteContainer``.
     - Its own ``OfxHost``, passed to ``Plugin::load(OfxHost*)``. The
       ``OfxHost``'s ``host`` member must be a property set that the host's
       property suite can read, and its ``fetchSuite`` must return the host's
       suites.
   * - ``PluginBinary`` (``ofxPluginBinary.h``)
     - Nothing.
     - An ``OfxPlugin*`` from its own loader or a linked-in plugin, passed to
       ``Plugin(OfxPlugin*, bundlePath)``.
   * - ``Plugin`` (``ofxPlugin.h``)
     - An ``OfxHost*``, for ``setHost``.
     - Its own calls to ``setHost`` and ``mainEntry``. ``EffectDescriptor``,
       ``EffectInstance`` and ``InteractDescriptor`` send actions through a
       ``Plugin&``, so the host must replace those too.
   * - ``EffectDescriptor``, ``EffectInstance`` (``ofxEffect.h``)
     - ``Plugin``, ``PropertySet``, ``ParamSet``, ``Clip`` and ``Image``, and
       the timeline for ``currentTime()``.
     - Its own ``OfxImageEffectSuiteV1``, since ``effectSuite()`` treats every
       effect handle as an ``EffectBase``, and its own overlays, since
       ``InteractInstance`` needs an ``EffectInstance``. If the host still
       uses ``Plugin::describe()`` and ``describeInContext()``, which create
       ``EffectDescriptor``\ s, its suite must pass the descriptors' handles
       on to ``effectSuite()``.
   * - ``Param``, ``ParamSet`` (``ofxEffect.h``)
     - ``PropertySet``, and the owning effect's ``currentTime()``.
     - An override of ``EffectBase::paramSetHandle()`` that returns its own
       parameter set, and its own ``OfxParameterSuiteV1`` that passes handles
       it didn't create on to ``paramSuite()``. Descriptors still use
       ``Param``: the plugin defines parameters on the descriptor, and the
       host builds its own parameters from those parameters' property sets.
   * - ``Clip``, ``Image`` (``ofxEffect.h``)
     - ``PropertySet`` (an ``Image`` is one), and the clip's ``owner``, an
       ``EffectInstance``.
     - Can't be replaced, since ``effectSuite()`` treats every clip and image
       handle as a ``Clip`` or ``Image``. Derive from these classes instead:
       ``makeClip()`` creates the host's clips, ``fetchImage()`` returns the
       host's images with ``clip`` set, and ``releaseImage()`` takes them
       back.
   * - The timeline and ``currentTime()`` (``ofxDefaultSuites.h``,
       ``ofxEffect.h``)
     - ``timeline()``, the state behind the default timeline suite.
     - Its own ``OfxTimeLineSuiteV1``, and an override of
       ``EffectBase::currentTime()`` that returns the same time, so that
       ``paramGetValue`` and ``paramSetValue`` use the time the plugin gets
       from ``getTime``.
   * - ``InteractDescriptor``, ``InteractInstance`` (``ofxInteract.h``)
     - ``Plugin``, ``EffectDescriptor`` (which holds the overlay's entry
       point), ``EffectInstance``, ``PropertySet``, and a ``DrawContext`` for
       ``draw()``.
     - Its own ``OfxInteractSuiteV1``, since ``interactSuite()`` treats every
       interact handle as an ``InteractBase``, and its own calls to the entry
       point that ``overlayEntryPoint()`` returns.
   * - ``DrawContext`` (``ofxDrawSuiteHost.h``)
     - Nothing.
     - Its own ``OfxDrawSuiteV1``. Since ``InteractInstance::draw()`` needs a
       ``DrawContext``, the host sends Draw through
       ``InteractDescriptor::call()``, with in-args that it builds itself.

Most hosts keep the pieces and customize them by overriding virtuals:

* ``EffectInstance``: ``fetchImage()``, ``releaseImage()`` and
  ``clipProperties()``, which a host must implement; ``makeClip()``,
  ``clipRegionOfDefinition()`` and ``abort()``; ``currentTime()`` and
  ``paramSetHandle()``, from ``EffectBase``; and ``beforeAction()`` and
  ``afterAction()``, around every action.
* ``InteractInstance``: ``beforeAction()`` and ``afterAction()``, around
  every action; and ``redrawRequested()`` and ``buffersSwapped()``, called by
  ``interactRedraw`` and ``interactSwapBuffers``.
* ``DrawContext``: ``standardColour()``, for ``getColour``, and an
  ``on...()`` virtual for each other draw suite call, which a host must
  implement; and ``onOpen()``.

``DrawContext`` is the object behind ``OfxDrawContextHandle``. It is an
interface, not a renderer: it enforces the specification's rules (calls only
during a Draw action, argument checks, and the colour, line width and stipple
a plugin can read back) and passes the drawing to those virtuals. The test
host's versions of these pieces are in ``TestHost/src/``.
``RecordingDrawContext`` (``DrawRecorder.h``) records each draw call and can
rasterise the result. ``testhost::EffectInstance``, ``TestClip`` and
``TestImage`` (``Effect.h``) hold the pixel buffers. ``Overlay`` and
``CountingInteractInstance`` (``Interact.h``) script an overlay session, and
``Host.cpp`` sets the host's identity and registers its suites.

Mixing the host side with C calls
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Every object in ``openfx::host`` is what its C handle points to. ``handle()``
returns the handle, also on a const object, and the static ``from(handle)``
returns the object. These classes have both: ``PropertySet``, ``EffectBase``
(a descriptor or instance, for ``OfxImageEffectHandle``), ``Clip``, ``Image``
(a ``PropertySet``, whose handle is the image's property set), ``ParamSet``,
``Param``, ``InteractBase`` (for ``OfxInteractHandle``) and ``DrawContext``.
``Host::ofx()`` returns the ``OfxHost*`` to give a plugin. ``from()`` is an
unchecked cast, so use it only on handles these objects gave out.

The suites are plain C structs of function pointers: ``PropertySet::suite()``,
``effectSuite()``, ``paramSuite()``, ``interactSuite()``, ``drawSuite()``,
``memorySuite()``, ``multiThreadSuite()``, ``messageSuiteV1()`` and ``V2()``,
``progressSuiteV1()`` and ``V2()``, and ``timeLineSuite()``. Host code can
call them as a plugin would, return them from its own ``fetchSuite``, or pass
calls on to them from its own suites for handles it didn't create.

Host code reads and writes a property set with ``PropertySet``'s own
functions (``set``, ``getInt``, ``getDouble``, ``getString``, ``define``), or
through the C suite with ``PropertyAccessor`` and the generated
``openfx::host::propsets`` classes over ``PropertySet::suite()``. To send a
plugin an action, call ``Plugin::call(action, handle, inArgs, outArgs)``,
which just calls the plugin's main entry, or
``EffectInstance::action(name, inArgs, outArgs)``, which adds the instance's
hooks and its CreateInstance tracking.

Host objects don't adopt or release anything: the host owns every object, and
a plugin holds only handles to them.

.. code-block:: cpp

   namespace host = openfx::host;

   // C++ to C: set a property on an instance through the C suites.
   OfxPropertySetHandle props = nullptr;
   host::effectSuite()->getPropertySet(instance.handle(), &props);
   host::PropertySet::suite()->propSetDouble(props, kOfxImageEffectPropFrameRate, 0, 24.0);

   // C to C++: a function in a host-specific suite that takes a clip handle.
   OfxStatus myClipCall(OfxImageClipHandle handle) noexcept {
     return openfx::callAtCBoundary([&] {
       host::Clip* clip = host::Clip::from(handle);
       if (!clip || !clip->owner)
         return kOfxStatErrBadHandle;
       return useClip(*clip);  // may throw
     });
   }

   // Send a host-specific action, with an argument that no driver sets.
   host::PropertySet in;
   in.set("com.example.Reason", 0, "low memory");
   OfxStatus status = instance.action("com.example.FlushAction", &in, nullptr);

Exceptions and the C boundary
-----------------------------

When a C call fails, the wrappers throw ``openfx::OfxException``, whose
``code()`` is the status, or one of its subclasses:
``PropertyNotFoundException`` for a missing property (``kOfxStatErrUnknown``),
``ClipNotFoundException``, ``ImageNotFoundException``, and
``SuiteNotFoundException`` for a missing suite
(``kOfxStatErrMissingHostFeature``).

No exception may escape a function called through a C function pointer: a
plugin's ``setHost`` and main entry, an overlay's entry point, a thread
function passed to ``multiThread``, and each suite function and
``fetchSuite`` a host provides. ``openfx/ofxExceptions.h`` has three
functions to help, none of which throws:

``callAtCBoundary(f, fallback = kOfxStatFailed)``
    Runs ``f``, which returns an ``OfxStatus``. If ``f`` throws,
    ``callAtCBoundary`` logs the exception and returns a status for it.

``statusFromCurrentException(fallback)``
    In a ``catch`` block, returns the status for the current exception: an
    ``OfxException``'s ``code()``, ``kOfxStatErrMemory`` for
    ``std::bad_alloc``, or ``fallback`` for anything else.

``logCurrentException(context, args...)``
    In a ``catch`` block, logs ``context: what()``, with the ``{}`` in
    ``context`` filled from ``args``.

The bindings already catch exceptions at these boundaries, so your code
behind them may throw:

* **Plugin side.** If an action throws, ``PluginEntry`` and
  ``ImageEffectPlugin::dispatch()`` return the exception's code,
  ``kOfxStatErrMemory`` for ``std::bad_alloc``, or ``kOfxStatFailed`` for
  anything else. If the plugin class's constructor throws in ``setHost``,
  every later action returns the exception's code, or ``kOfxStatErrFatal``.
  ``InteractPlugin::mainEntry()`` and ``dispatch()`` do the same for an
  overlay. ``multiThread()`` catches exceptions in the worker threads and,
  once all the workers finish, rethrows the first exception on the calling
  thread.
* **Host side.** Every suite function in ``openfx::host`` runs its body
  through ``callAtCBoundary``, so your code behind those functions
  (``fetchImage()``, ``releaseImage()``, ``clipRegionOfDefinition()``, and the
  ``InteractInstance`` and ``DrawContext`` virtuals) may throw, and the plugin
  gets a status. An exception from ``abort()`` counts as "don't abort". The
  default ``multiThread`` returns ``kOfxStatFailed`` if a thread function
  throws. ``~Plugin``, which sends Unload, and ``destroyInstance()`` log an
  exception from the action instead of throwing it.

MSVC's ``/EHsc`` is fine for both. The ``c`` lets the compiler assume that a
function *declared* ``extern "C"`` never throws, and drop a ``catch`` around a
direct call to such a function. The host side calls plugins only through
function pointers, where MSVC keeps the ``catch``. In your own code under
``/EHsc``, don't rely on a ``catch`` around a direct call to an
``extern "C"`` function.

Anywhere else, handle the boundary yourself. If a C entry point of your own
calls the wrappers, wrap its body:

.. code-block:: cpp

   OfxStatus myMainEntry(const char* action, const void* handle,
                         OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
     return openfx::callAtCBoundary(
         [&] { return handleAction(action, handle, inArgs, outArgs); });
   }

Code that must continue after a failure catches the exception itself:

.. code-block:: cpp

   try {
     renderTile(tile);
   } catch (...) {
     openfx::logCurrentException("tile {}", tile.index);
     status = openfx::statusFromCurrentException(kOfxStatFailed);
   }

Symbol visibility
-----------------

A plugin should export only the OFX entry points, ``OfxGetNumberOfPlugins``,
``OfxGetPlugin`` and ``OfxSetHost``, so that it shares no symbols with its
host or with other plugins. On macOS and Linux, when two binaries export the
same symbol, the dynamic loader may bind both to one definition. A plugin can
then share a function's static data with its host, or run the host's copy of a
function, which may come from another version of the same library. Inline
functions, templates and static members are such symbols, even in a
header-only library. The bindings have them too, such as the ``Logger``'s
settings, so a plugin that exports them may set its host's log level and
handler when it means to set its own.

The C headers mark only the entry points, with ``OfxExport``, and leave the
visibility of everything else to the build. The bindings' headers do the same.
What follows is a recommendation for a plugin's build, which the headers don't
enforce. A host makes its own choice, such as letting its own shared libraries
share one copy of the bindings' state.

On macOS and Linux, link the plugin with a list of the symbols to export (an
exported-symbols list on macOS, a version script on Linux), so that nothing
else is exported. ``OfxSetHost`` is optional, so the list gives it as a
pattern, which a linker doesn't require to match. Hidden visibility alone
isn't enough: libc++ gives some of its types default visibility, so a plugin
built with ``-fvisibility=hidden`` still exports their typeinfo, and a static
library built with default visibility exports its symbols from any plugin that
links it. Build the plugin with ``-fvisibility=hidden`` as well, so that the
compiler treats the plugin's own symbols as local.

With CMake, ``add_ofx_plugin()`` builds with hidden visibility and links with
that list. For a plugin target made some other way, call
``openfx_export_entry_points()``. Both are in ``cmake/OpenFX.cmake``, which
``find_package(openfx)`` includes when the package comes from Conan.

.. code-block:: cmake

   add_library(MyPlugin MODULE plugin.cpp)
   openfx_export_entry_points(MyPlugin)

With pcons 0.34 or later, set the plugin target's ``exported_symbols`` option:

.. code-block:: python

   plugin.set_option("exported_symbols", ["OfxGetNumberOfPlugins", "OfxGetPlugin", "OfxSetHost*"])

A Windows DLL exports only what is marked ``dllexport``, which ``OfxExport``
in ``ofxCore.h`` does for the entry points, so neither is needed there.
``openfx_export_entry_points()`` does nothing on Windows, and pcons refuses a
pattern there, so set the option only on other platforms.

Link a plugin's dependencies, such as fmt, spdlog or OpenCV, statically,
built with hidden visibility. A dependency that has to be a shared library
should be the plugin's own copy, in its bundle, found through an
``@loader_path`` rpath on macOS or an ``$ORIGIN`` rpath on Linux. On Windows, put
the DLL beside the ``.ofx`` and give it a name of its own: Windows uses a DLL
of the same name that the process has already loaded, such as the host's
copy. Whether Windows looks beside the ``.ofx`` at all depends on how the host
loads the plugin, so a plugin that can't count on it loads the DLL itself,
by its full path.

Property access
---------------

``PropertyAccessor`` (``ofxPropsAccess.h``) reads and writes one property set
through the C property suite. ``get<id>()``, ``set<id>()``, ``getAll<id>()``,
``setAll<id>()`` and ``getStruct<id, S>()`` take a ``PropId``, which carries
the property's name, type and dimension from the metadata, so a wrong name or
type is a compile error. For a property with more than one type, give the type
too: ``get<PropId::OfxParamPropDefault, double>()``. The raw calls take any
property by name (see `Mixing the wrappers with C calls`_).

``getStruct<id, S>()`` reads a property of two, three or four numbers as a
struct with as many members, such as ``OfxPointD``, ``OfxRangeI`` or
``OfxRectD``, and ``set<id>()`` of such a struct writes it.
``getPointD<id>()``, ``getPointI<id>()``, ``getRectD<id>()`` and
``getRectI<id>()`` are short for the most common structs.

``setAll<id>()`` leaves a property of variable dimension with exactly the
values given. If the property held more values, ``setAll`` resets it first, so
a choice parameter's options can be shortened on an instance. A string
property's values may be passed as ``std::string``.

``exists<id>()`` and ``exists(name)`` check at run time whether the property
set has the property. Don't confuse them with ``prop::exists<id>()``, which
checks at compile time that ``id`` is declared in the metadata. That function
is for generic code, and says nothing about any property set.

Every call is strict. It throws ``PropertyNotFoundException`` if the set
doesn't have the property (``kOfxStatErrUnknown``), and ``OfxException`` with
the suite's status for any other failure. The message gives the property and
the status. Nothing is logged: the exception is the only report. For a
property that may be missing, see `Missing properties`_.

Strings
~~~~~~~

``get<id>()``, ``getAll<id>()`` and the generated getters return string and
enum properties as ``openfx::CStringView`` (``ofxCStringView.h``), or a
``std::vector`` or ``std::array`` of them. With a plain ``const char*``,
``==`` compares addresses, so ``image.pixelDepth() == kOfxBitDepthFloat``
could be false even when the text matches. ``CStringView``'s ``==`` and
``!=`` compare the text, against a ``const char*``, ``std::string_view``,
``std::string`` or another ``CStringView``. ``CStringView``\ s also order by
content, so sorting and ``std::set`` work on the text.

``CStringView`` converts implicitly to ``const char*`` and
``std::string_view``, so you can pass it straight to a C call or a
``string_view`` parameter. ``std::string(s)`` copies the text, and ``<<``
streams it, so ``openfx::format()`` and the ``Logger`` accept a
``CStringView``. ``std::format`` and fmt format it as a ``std::string_view``.
A ``CStringView`` is never null: a null from the host reads as ``""``. Use
``c_str()`` for printf and other varargs functions, which can't take a class
type. The raw calls and the multi-type getter return the type you ask for, so
``getRaw<const char*>(name)`` and ``get<id, const char*>()`` return a
``const char*``.

.. code-block:: cpp

   CStringView depth = image.pixelDepth();
   if (depth == kOfxBitDepthFloat)           // compares the text
     std::printf("%s\n", depth.c_str());     // varargs take the pointer
   std::string kept(depth);                  // a copy that outlives the image

``CStringView`` owns nothing. The host owns the characters, and may reuse them
at the plugin's next suite call or when the action ends. Copy them into a
``std::string`` to keep them longer.

Under the strictest lifetime, the next suite call may end the last string.
Each getter is a suite call, so two host strings in one expression, or two
results held at once, may leave the first one invalid:

.. code-block:: cpp

   if (src.pixelDepth() == dst.pixelDepth())          // the second read may end the first
     ...
   if (std::string(src.pixelDepth()) == dst.pixelDepth())   // safe: a copy, then a read
     ...
   if (src.depthEnum() == dst.depthEnum())            // safe: enums, not strings
     ...

``Image`` and ``Clip`` give the pixel depth and components as enums, which
hold no host string: ``depthEnum()`` and ``componentsEnum()``, and on ``Clip``
also ``unmappedDepthEnum()`` and ``unmappedComponentsEnum()``. So do the
generated accessors of the property sets that have those properties, such as
``propsets::OpenGLTexture`` for the texture that ``clipLoadTexture`` returns.
The enums cover every depth and component layout in the specification,
including half float and ``None``. Each returns an empty ``std::optional`` for
a value that they don't cover, such as a host's own components, so two
different values of that kind compare equal; compare the strings to tell them
apart. A string argument that the dispatch passes to a virtual, such as the
context of ``describeInContext``, is a copy and lasts until the virtual
returns.

Missing properties
~~~~~~~~~~~~~~~~~~

Every call throws ``PropertyNotFoundException`` for a missing property, even
an optional one that the specification lets a host or plugin leave out. The
generated headers mark optional properties in the comment above their methods:

.. code-block:: cpp

   // kOfxImageEffectPropCPURenderSupported (optional)

There are two ways to access a property that may be missing.

``soft()`` returns a copy of a ``PropertyAccessor`` or generated ``propsets``
object that tolerates a missing property but no other failure. Writing or
resetting a missing property does nothing, and reading a missing property
returns the fallback for the property's type:

.. list-table::
   :header-rows: 1

   * - Type
     - Fallback
   * - ``int``, ``bool``
     - ``0``, ``false``
   * - ``double``
     - ``0.0``
   * - a string
     - ``""``, never null
   * - ``void*``
     - ``nullptr``
   * - a dimension
     - ``0``, so a soft ``getAll()`` of a variable-dimension property returns
       no values

The copy works like the original, and its setters chain in the same way:

.. code-block:: cpp

   bool overlays = host.soft().supportsOverlays();       // false on a host without it
   desc.soft().setPluginDescription("Gain").setVersionLabel("1.0");
   CStringView space = props.soft().get<PropId::OfxImageClipPropColourspace>();
   int pass = props.soft().getRaw<int>("com.example.Pass");

A soft copy still throws for any other failure, such as a bad handle, an index
out of range or a value of the wrong type.

``PropertyAccessor``'s ``find<id>(index)`` and ``findRaw<T>(name, index)``
return a ``std::optional``, which is ``std::nullopt`` if the property is
missing. That distinguishes a missing property from a property that holds the
fallback value. Other failures throw, as with ``get``. The generated classes
have no ``find``; use the ``PropertyAccessor`` returned by their ``props()``.

.. code-block:: cpp

   if (auto path = props.find<myhost::PropId::MyHostProjectPath>())
     openProject(*path);   // a property specific to MyHost

Use the strict calls for a property the set must have, where a missing
property is a bug. Use ``soft()`` where the fallback value is good enough: a
capability that an older host lacks, a property that a plugin need not set,
or a host-specific property read in a different host. Use ``find()`` when you
need to know that the property is missing.

A soft setter does nothing when the set lacks the property, so the plugin
can't tell that the value wasn't kept. Where that matters, as when a plugin
falls back to something else on a host without the property, use the strict
setter and catch ``PropertyNotFoundException``.

Suites
------

``SuiteContainer`` (``ofxSuites.h``) holds suite pointers by name and version.
``get<SuiteType>()`` and ``has<SuiteType>()`` look up a suite by its C struct
type, and ``get<T>(name, version)`` and ``has(name, version)`` by name. To use
a suite type that the headers don't know about, such as a host's own suite or
a suite newer than the headers, register the type once at global scope, ahead
of any code that looks up the suite:

.. code-block:: cpp

   OPENFX_DEFINE_SUITE(MyHostWidgetSuiteV1, kMyHostWidgetSuite, 1);

Then ``get<MyHostWidgetSuiteV1>()`` and ``has<MyHostWidgetSuiteV1>()`` work
as for any other suite. ``get<T>()`` of an unregistered suite type does not
compile. ``fetchSuites()`` fills a plugin's ``ImageEffectPlugin::suites`` in
the Load action; a host's ``fetchSuite`` looks in ``Host::suites()``.

Generated metadata
------------------

``ofxPropsMetadata.h``, ``ofxPropsBySet.h``, ``ofxEnums.h`` and both
``ofxPropSetAccessors.h`` are generated from the ``@propdef``, ``@propset``
and ``@actiondef`` blocks in ``include/*.h``, which are also the source of the
:doc:`property reference <../Reference/ofxPropertiesReferenceGenerated>`.
``ofxStatusStrings.h`` is generated from the status codes defined in the C
headers, ``ofxSuiteList.h`` from the suite structs and name macros, and
``ofxColourspaceList.h`` from the native colour config header included by
``ofxColour.h``. Don't edit the generated files by hand; edit the C headers and
regenerate them:

.. code-block:: sh

   uvx pcons run gen-props   # or: uv run scripts/gen-props.py; uv run scripts/gen-props-doc.py

``Documentation/README.md`` documents the metadata block format.

Accessor method names come from the property name, without the ``Ofx``, the
``Prop`` and the object type: ``kOfxImageClipPropConnected`` becomes
``connected()``, and ``kOfxImageEffectPropSupportedPixelDepths`` becomes
``supportedPixelDepths()`` and ``setSupportedPixelDepths()``. Other
qualifiers stay, as in ``setOpenGLPixelDepth()`` for
``kOfxOpenGLPropPixelDepth``. The object type also stays where two properties
in a set would otherwise get the same method (``type()`` and
``paramType()``). The names follow the ``#define``, which for a few
properties differs from the string value:
``kOfxImageEffectPropProjectPixelAspectRatio`` is
``"OfxImageEffectPropPixelAspectRatio"``, and its methods are
``projectPixelAspectRatio()`` and ``setProjectPixelAspectRatio()``. Its
``PropId`` is ``PropId::OfxImageEffectPropProjectPixelAspectRatio``, which,
like every ``PropId``, is the ``#define`` without the ``k``. In the generated
headers, a comment above each property's methods gives its ``#define``, and
its string value if different, so you can search for either. The comment ends
in "(optional)" if the property may be missing (see `Missing properties`_). A
property of variable dimension has a getter that takes an index and another
that returns all values: ``supportedContexts(i)`` and
``supportedContextsAll()``. A parameter type's own set, such as
``ParamDouble``, reads and writes the default and the ranges as the
parameter's value type: ``setDefaultValue(1.0)`` and ``defaultValueAll()``.
``ParamValue`` serves parameters of every type, so there the call gives the
type: ``defaultValue<double>(i)`` and ``defaultValueAll<double>()``. A property
whose values form a point, a range, a rectangle or a colour is read and written
as the struct: ``OfxPointD``, ``OfxRangeD``, ``OfxRectI``, ``OfxRGBColourD`` and
so on, as in ``renderScale()`` and ``setFrameRange({1, 100})``. The ``struct``
key of the property's ``@propdef`` says which.

A host with its own properties lists them in a YAML file and generates their
metadata in its own namespace with ``gen-props.py host-metadata``.
``PropertyAccessor`` then reads them by ``PropId``, as it does OpenFX's own
properties: ``props.get<myhost::PropId::MyHostViewerProcess>()``. Other hosts
don't have these properties, so a plugin reads them through ``soft()`` or
``find()``. The generated
header also defines a C macro for each property, as the OFX headers do:

.. code-block:: cpp

   #define kMyHostViewerProcess "com.example.myhost.ViewerProcess"

Each ``#define`` is guarded by ``#ifndef``, so the host's own C header can
define the macro first, and a ``static_assert`` checks that the two
definitions agree.
``openfx-cpp/examples/host-specific-props/`` has an example.

Logging
-------

``openfx/ofxLog.h`` is a small thread-safe logger with ``{}``-style
formatting: ``Logger::debug``, ``info``, ``warn`` and ``error``, a settable
level, and a settable handler to send messages elsewhere.
``Logger::setLevel(Logger::Level::Off)`` turns logging off. Messages below the
level are not formatted. Log calls never throw, so they are safe at a C
boundary. ``Logger::logToFile`` sends the log to a file, for hosts whose
standard output goes nowhere, and
``Logger::logToFileFromEnvironment("MYPLUGIN_LOG")`` does the same at debug
level when that environment variable gives a file. At debug level, the plugin
base classes log each action and the status it returned. Each line includes
the ID of the thread that logged it, in the form the system's debugger shows.
``Logger::setLogHandler(nullptr)`` restores the default handler, which writes
to standard output. A plugin that exports only the OFX entry points has a
logger of its own, apart from its host's (see `Symbol visibility`_).
See ``openfx-cpp/include/openfx/README-logging.md`` for details.

Testing
-------

The CMake build compiles the unit tests in ``openfx-cpp/tests``, the test
host, and, with the example plugins on, the plugins that use the bindings. It
registers their tests with CTest:

.. code-block:: sh

   scripts/build-cmake.sh -G Ninja Release      # build everything (see install.md)
   ctest --test-dir build/Release --output-on-failure
   ctest --test-dir build/Release -L openfx-cpp # only the unit tests
   ctest --test-dir build/Release -L host       # only the host against the plugins

The unit tests are built twice, at C++20 and at C++17 (with tcb-span), and
each source file is a separate test at each standard: ``openfx-cpp.NAME`` and
``openfx-cpp.cxx17.NAME``. The ``host.*`` tests run the test host against the
example and Support plugin bundles in ``build/Release/plugins``.
``OFX_BUILD_OPENFX_CPP_TESTS`` (on by default) builds the unit tests and the
host; the host tests also need ``BUILD_EXAMPLE_PLUGINS``, which the script
turns on. ``OFX_BUILD_OPENFX_CPP_CHECK`` (on by default) adds an
``openfx-cpp-check`` target that compiles every header at C++17 and C++20,
along with the minimal plugin above.

pcons builds and runs the same tests, and adds clang-tidy and sanitizer
builds:

.. code-block:: sh

   uvx pcons BUILD_PLUGINS=1                # the test host and the plugin bundles
   uvx pcons -B build/pcons/release test    # the unit tests, and the host against the bundles
   uvx pcons -B build/pcons/tidy CLANG_TIDY=1      # clang-tidy alongside every compile
   uvx pcons -B build/pcons/asan SANITIZE=1 test   # ASan and UBSan

``TestHost/fuzz.py`` runs the test host with randomised host choices, to find
assumptions a plugin makes about its host.

Status
------

Prerelease. The headers are complete enough to write a real filter or host,
but the interfaces may still change. Fields and field rendering work through
the generated properties and their enum getters, and OpenGL (V1) overlay
interacts through ``InteractPlugin`` and ``setOverlayInteractV1()``, though
they draw with OpenGL calls of their own. These parts of OpenFX have no
wrappers yet:

* the OpenGL render suite (``renderDevice()`` covers GPU render through
  properties: Metal, CUDA and OpenCL)
* parametric parameters
* the dialog suite
* the OCIO and full colour management styles (basic and core are covered)

For those, call the C suites directly through ``SuiteContainer``. Register a
suite the headers don't know with ``OPENFX_DEFINE_SUITE`` (see `Suites`_).
