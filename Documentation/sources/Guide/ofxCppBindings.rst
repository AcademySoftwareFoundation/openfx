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

``openfx/`` (namespace ``openfx``), for plugins and hosts:

* ``ofxPropsAccess.h``: the type-safe ``PropertyAccessor``
* ``ofxPropsMetadata.h`` and ``ofxPropsBySet.h``: property metadata
* ``ofxEnums.h``: an enum for each enum property's values, such as
  ``PixelDepth`` and ``Context``, generated from the metadata
* ``ofxCStringView.h``: ``CStringView``, the string type that
  ``PropertyAccessor``'s getters return
* ``ofxSuites.h``: ``SuiteContainer``
* ``ofxPixels.h``: pixel sizes, and views of an image's pixels
* ``ofxCoords.h``: canonical and pixel coordinates, and rectangle arithmetic
* ``ofxColourspaces.h``: colour management styles and the native config's
  colourspaces
* ``ofxExceptions.h``, ``ofxLog.h`` and ``ofxStatusStrings.h``: exceptions,
  logging and status strings
* ``ofxMisc.h``: helpers for rectangles, points and per-clip property names
* ``ofxSpan.h``: ``std::span``, or a substitute before C++20
* ``ofxGuardedText.h``: ``GuardedText``, a string copy whose memory can be made
  inaccessible, for test tools

``openfx/plugin/`` (namespace ``openfx::plugin``), for plugins only:

* ``ofxPluginBase.h``: the ``ImageEffectPlugin`` action dispatcher, and
  ``PluginEntry`` and ``PluginEntries`` to export it
* ``ofxEffect.h``: ``ImageEffect``, ``ActionArgs`` and ``ImageMemory``
* ``ofxClip.h`` and ``ofxImage.h``: RAII ``Clip`` and ``Image`` wrappers
* ``ofxParam.h``: ``ParamSet``, and a class for each parameter type
* ``ofxProcessing.h``: ``PixelProcessor``, which runs a kernel over a render
  window on the host's threads
* ``ofxInteract.h`` and ``ofxDraw.h``: ``Interact`` and the ``InteractPlugin``
  dispatcher for overlays, and ``Draw`` for the OFX 1.5 draw suite
* ``ofxMessage.h``, ``ofxProgress.h``, ``ofxMemory.h``, ``ofxMultiThread.h`` and
  ``ofxTimeLine.h``: wrappers for the other suites
* ``ofxPropSetAccessors.h``: the generated accessor class for each property set,
  in ``openfx::plugin::propsets``, with getters for every property and setters
  for the properties that the plugin writes

``openfx/host/`` (namespace ``openfx::host``), for hosts only:

* ``ofxHost.h``: ``Host``, the ``OfxHost`` struct with its property set and
  suites
* ``ofxPropertySet.h``: ``PropertySet``, a property store driven by the metadata,
  with the property suite
* ``ofxPluginBinary.h``: ``PluginBinary``, which loads a plugin binary or bundle
  and lists its plugins, and the standard plugin search paths
* ``ofxPlugin.h``: ``Plugin``, which calls a plugin's main entry point
* ``ofxEffect.h``: the effect model (parameters, clips, images, descriptors, and
  an abstract ``EffectInstance`` that sends the actions), with the image effect
  and parameter suites
* ``ofxInteract.h``: the overlay model (``InteractDescriptor`` and
  ``InteractInstance``, which send the draw, pen, key and focus actions), with
  the interact suite
* ``ofxDrawSuiteHost.h``: the draw suite, and the abstract ``DrawContext`` that a
  host implements for it
* ``ofxDefaultSuites.h``: default memory, multithread, message, progress and
  timeline suites
* ``ofxStringLifetime.h``: ``Strings``, which sets how long the strings that the
  suites return stay valid, using the lifetimes proposed in OpenFX issue #273
* ``ofxPropSetAccessors.h``: the generated accessor class for each property set,
  in ``openfx::host::propsets``, with getters for every property and setters for
  the properties that the host writes

Code in ``openfx/`` takes the suites it needs as arguments, so a plugin can
pass the host's suites and a host can pass its own. ``plugin/`` and ``host/``
each have an ``ofxPropSetAccessors.h`` with the same class names; the
namespace tells them apart.

``openfx-cpp/examples/`` has example plugins to start your own from. Its
``README.md`` lists what each one shows, and which to read first.

These programs in the OpenFX tree also use the bindings, and serve as their
tests:
``TestHost/`` (a command-line host built on the host side),
``Examples/TestProps/`` (a plugin that checks a host's property sets against
the metadata), ``Examples/CppGain/`` (a gain filter that uses only the
plugin-side wrappers) and ``openfx-cpp/examples/minimal-plugin/minimal.cpp``,
the plugin below.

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

To set a parameter, for example from an overlay or a button, call
``setAt(param, time, value)``. If the parameter already has keys, it sets a
key at that time; otherwise it sets the current value, so it doesn't start an
animation. ``valueOf(param, time)`` is the matching way to read a value. The
contexts and actions themselves are described in :doc:`ofxImageEffectContexts
</Reference/ofxImageEffectContexts>` and :doc:`ofxImageEffectActions
</Reference/ofxImageEffectActions>`.

Here is the complete plugin, a brightness filter on float RGBA images, from
``openfx-cpp/examples/minimal-plugin/minimal.cpp``:

.. literalinclude:: ../../../openfx-cpp/examples/minimal-plugin/minimal.cpp
   :language: cpp

The examples in this guide leave out the namespaces. ``minimal.cpp`` refers to
the plugin side through an alias, ``namespace ofx = openfx::plugin;``, as in
``ofx::ImageEffect``. A ``using namespace openfx::plugin;`` also works, but
then names such as ``Image`` and ``Clip`` can clash with the plugin's own.

``Examples/CppGain/cppgain.cpp`` is a fuller version of the same plugin, with
every pixel depth, multithreading, progress reporting, abort checks, OFX 1.5
colour management and Metal render.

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
``setClipPreferredColourspaces``. If an effect can run with no input
connected, it should set the components of its output clip. The host then has
no input to take them from, and may not offer any.

``getRegionsOfInterest`` and ``getFramesNeeded`` also return their results in
one property per input clip.
``RegionsOfInterestOutArgs::setClipRoI(clip, region)`` sets the region the
effect needs from a clip, and
``FramesNeededOutArgs::setClipFrameRanges(clip, {{time - 1, time + 1}})`` sets
the ranges of frames it needs. Both classes have ``props()`` and ``soft()``,
as ``ClipPreferencesOutArgs`` does.

Render code works in pixels, while regions of definition and interest are
canonical. ``openfx/ofxCoords.h`` converts between the two with the render
scale and pixel aspect ratio: ``toPixel`` and ``toCanonical`` for points,
``toPixelEnclosing`` for a canonical rectangle, which it rounds outwards to
the pixels that cover it, and ``toCanonical`` for a pixel rectangle. It also
has ``intersection``, ``boundingBox`` and ``isEmpty`` for rectangles. They
treat empty rectangles the same way as ``ofxsCoords.h`` in openfx-supportext,
so a plugin ported from it behaves as before: converting an empty rectangle,
or intersecting two rectangles that are apart, gives ``{0, 0, 0, 0}``, and two
rectangles that meet along an edge intersect in an empty rectangle on that
edge.

A plugin may change its tiles and GPU render support on an instance, typically
in ``instanceChanged``: ``effect.instance().setSupportsTiles(false)``. Until
it does, the instance has the values from the descriptor.

``hostProps()`` returns the host's properties, such as
``hostProps().supportsOverlays()``. It needs the property suite, which the
plugin fetches in the Load action, so override ``load()`` to check what the
host supports. (``setHost()`` isn't virtual.)

A plugin that declares GPU render support calls ``renderDevice(in)`` in each
render to get the API the host has enabled (``RenderDevice::Api::Metal``,
``Cuda``, ``OpenCL``, ``OpenGL`` or ``Cpu``) and the host's command queue or
stream. Each image's ``data()`` is then that API's memory, such as an
``id<MTLBuffer>``. The properties that enable an API are optional, so
``renderDevice`` returns ``Cpu`` if the host sets none of them. CppGain
renders float RGBA on Metal this way.

A GPU support flag's setter also takes a bool:
``desc.setCudaRenderSupported(true)``. A string such as ``"false"`` is stored
unchanged. ``setOpenCLRenderSupported()`` declares support for OpenCL buffers,
which the host passes in ``kOfxImagePropData``. ``setOpenCLSupported()``
declares support for OpenCL images, which the host passes in
``kOfxImageEffectPropOpenCLImage``. Get an OpenCL image with
``Image::openCLImage()``; its ``data()`` is null.

Pixels and render loops
~~~~~~~~~~~~~~~~~~~~~~~

``Image::pixels()`` returns a ``PixelView``, which reads the image's address,
bounds and row bytes once, so that render threads don't need to call the
property suite. ``view.at(x, y)`` returns the address of a pixel, or null
outside the image's bounds, like Support's ``getPixelAddress``.
``view.as<float, 4>()`` checks that the image holds float RGBA pixels and
returns a ``TypedPixelView<float, 4>``, whose ``row(y)`` and ``pixel(x, y)`` do
no further checks. A missing image gives an empty view, whose ``at()`` always
returns null.

``PixelProcessor`` (``ofxProcessing.h``) runs a kernel over a render window on
the host's threads. It does the same job as Support's ``ImageProcessor``, but
you don't need to write a class for each kernel. The first image is the
destination, and the rest are sources:

.. code-block:: cpp

   const PixelView dst = dstImage.pixels(), src = srcImage.pixels();
   const bool finished = PixelProcessor(suites(), effect).forEachPixel<float, 4>(
       window,
       [=](float* out, const float* in) {
         for (int c = 0; c < 4; ++c) out[c] = in ? in[c] * gain : 0.0f;
       },
       dst, src);

* The kernel is passed a pointer to the pixel in each image. If it takes two
  more arguments before the pointers, they are the pixel's ``x`` and ``y``. A
  source pointer is null where the source has no pixel.
* ``forEachRow()`` is for a kernel that has its own loop. It calls the kernel
  once for each run of pixels in a row, with the run's start, its length and
  its first pixel in each image.
* For images of different types, pass ``TypedPixelView`` objects:
  ``forEachPixel(window, op, dst.as<float, 4>(), mask.as<const float, 1>())``.
* The window is clipped to the destination's bounds. The rows are split into
  bands in the same way as in Support: about one thread per 4096 pixels, up to
  the number of CPUs. If there is only one band, it runs on the calling
  thread. ``setMaxThreads()`` and ``setMinPixelsPerThread()`` change the
  split.
* If you pass the effect, the processor checks for abort once per row, and
  returns false if the host asked it to stop. The result is ``[[nodiscard]]``,
  so the compiler warns if a render ignores it.

The kernel is a template parameter, so the compiler can inline it into the loop
over each row. Each row is split into runs of pixels in which every source is
either present or missing for the whole run, so testing a source pointer for
null adds no cost per pixel. The loop advances a pointer into each image by a
constant number of channels, which lets the compiler vectorize it.
Single-threaded, a gain or a blend runs as fast as a hand-written loop.

Capture the kernel's parameters by value. Each thread runs its own copy of the
kernel, so the kernel can't be mutable. Capture a large table by reference.

``multiThreadRows(suites, window, fn)`` (``ofxMultiThread.h``) splits a window
in the same way for code that has its own loops, and calls ``fn(band)`` for
each band. If the host has no multithread suite, ``multiThread()`` and
``multiThreadRows()`` run on the calling thread, and ``numCPUs()`` returns 1.

By default, each thread gets one contiguous band of rows. That works well for a
kernel that costs about the same on every row, such as a gain or a blend. If the
cost varies from row to row, as in a blur whose radius grows across the image or
a kernel that skips empty rows, the thread with the most expensive band finishes
last while the others wait. In that case, call ``setRowsPerChunk(k)``. Each
thread then takes ``k`` rows at a time until none are left, so all the threads
finish at about the same time.

``rowBandCount()`` still sets the number of threads, but there are never more
threads than chunks. Abort checks and exceptions work as they do with bands, and
the kernel's loops are still inlined. ``multiThreadRows()`` takes the setting in
a ``RowSplit``, along with ``minPixelsPerThread`` and ``maxThreads``:

.. code-block:: cpp

   const bool finished = PixelProcessor(suites(), effect)
                             .setRowsPerChunk(8)
                             .forEachPixel<float, 4>(window, kernel, dst, src);

   RowSplit split;
   split.rowsPerChunk = 8;
   multiThreadRows(suites(), window, [&](const OfxRectI& rows) { blurRows(rows); },
                   split);

Start with 8 rows. In a benchmark on 1920x1080 and 3840x2160 float RGBA images
with 10 threads:

* For kernels whose cost per row grows linearly or quadratically with y, chunks
  of 1 to 16 rows were 1.6 to 2 times as fast as bands. Chunks of 32 or 64 rows
  gained less, because the last chunks held the most expensive rows.
* For a uniform gain, on a CPU with cores of two speeds, chunks of 4 to 64 rows
  were up to 10% faster than bands. Single rows were 5 to 13% slower.

By default the bands run on the host's threads, through the multithread suite.
To run them somewhere else, call ``setExecutor(exec)`` on the processor, or use
``multiThreadRows(exec, suites, window, fn)``.

An executor is any callable ``exec(nBands, band)`` that:

* calls ``band(index, count)`` for each index in ``[0, count)``, where ``count``
  is ``nBands`` or fewer
* returns after every band has returned
* if a band throws, waits for the bands that are still running and then rethrows
  the exception

``HostExecutor(suites)`` is the default. ``InlineExecutor`` runs the bands one
after another on the calling thread. The executor doesn't affect how the rows
are split, the abort checks or the inlining of the kernel's loops; it adds one
indirect call per band. A single band always runs on the calling thread.

Use the host's threads if you can. The host knows what else it is running, so
when it renders several frames or effects at once it can share its threads among
them. A private pool assumes that it has every CPU to itself, so several pools,
or one pool used by several render threads, will oversubscribe the machine.

A private pool can help if the host's multithread suite starts new threads for
every call. That can take a hundred microseconds or more, compared with tens of
microseconds for a pool. The difference matters if a render calls the processor
many times on small windows, and much less for large windows. For a single small
window, one thread (``setMaxThreads(1)``) is often the fastest choice.

It takes only a few lines to use a plugin's own pool as an executor. This
example is for a pool whose ``submit(task)`` returns a ``std::future<void>``.
It runs band 0 on the calling thread and the rest on the pool. If a band
throws, it still waits for the others, because they refer to the caller's
stack:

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

Don't use this executor from one of the pool's own threads. If every thread in
the pool is waiting for tasks that are still in the queue, the pool deadlocks.

Per-instance state
~~~~~~~~~~~~~~~~~~

If you derive from ``ImageEffectPluginWithState<State>``, each instance of the
plugin has its own ``State`` object. The dispatcher creates it before
``createInstance()``, passing the ``ImageEffect`` to its constructor if the
constructor takes one. It deletes the object after ``destroyInstance()``, or if
``createInstance()`` fails. ``state(effect)`` returns the object, and throws if
``effect`` is a descriptor. The object's address is stored in
``kOfxPropInstanceData``, so don't use that property for anything else:

.. code-block:: cpp

   struct Cache { std::vector<float> table; };

   class Lookup : public ImageEffectPluginWithState<Cache> {
     OfxStatus render(ImageEffect& effect, ActionArgs& in) override {
       const std::vector<float>& table = state(effect).table;
       ...

A host may run several actions on one instance at the same time, especially
render, so use a lock for any state that changes after ``createInstance()``.

Parameter and clip changes
~~~~~~~~~~~~~~~~~~~~~~~~~~

Unless a plugin overrides ``instanceChanged()``, InstanceChanged goes to
``changedParam(effect, name, in)`` or ``changedClip(effect, name, in)``, as in
Support. The name is a copy, so it stays valid whatever suite calls the hook
makes. ``in`` has the time, the reason and the render scale: ``in.time()``,
``in.changeReasonEnum()`` (a ``ChangeReason``: ``UserEdited``,
``PluginEdited`` or ``Time``, or empty for a reason the specification doesn't
list) and ``in.renderScale()``.

.. code-block:: cpp

   OfxStatus changedParam(ImageEffect& effect, const std::string& name,
                          const propsets::ActionInstanceChanged_InArgs& in) override {
     if (name != "mode")
       return kOfxStatReplyDefault;
     showControlsFor(effect.params(), in.time());
     return kOfxStatOK;
   }

The specification requires a host to set all of these arguments, so reading
one that is missing throws an exception. To support a host that leaves some
out, read them through ``in.soft()`` (see `Missing properties`_):

.. code-block:: cpp

   ChangeReason reason = in.soft().changeReasonEnum().value_or(ChangeReason::UserEdited);

For some string properties, such as the context, an image's field or a pixel
depth, the specification lists the possible values. These properties also have a
getter that returns an enum: ``contextEnum()``, ``fieldEnum()``,
``fieldToRenderEnum()``, ``fieldOrderEnum()``, ``changeReasonEnum()``,
``depthEnum()``, ``componentsEnum()``, ``preMultiplicationEnum()`` and so on.
The getter returns an empty ``std::optional`` for a value that isn't in the
enum. If the property is a list, such as the supported pixel depths, the getter
(``supportedPixelDepthsEnums()``) returns a ``std::vector`` of enums and leaves
out any value that isn't in the enum.

Unlike a string from the host, an enum is still valid after the next suite call.
The enums are generated in ``ofxEnums.h``, with functions that convert them to
and from the property values, such as ``pixelDepthName()`` and
``pixelDepthFromName()``. Flags whose values are "false" and "true" have no
enum, but their setters also take a bool.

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
``kIdentifier`` and version, and constructs the plugin. It needs the full
class definitions, not just forward declarations. You can put each plugin in
its own source file, with the class definition in a header, and list them all
in the file that defines the two exported functions.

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
effect's parameters and clips. ``Interact::suggestedColour()`` returns the colour
the host suggests for drawing the overlay, or ``std::nullopt`` if it doesn't
suggest one.

If an overlay needs to keep state between actions, give the state's type as a
second template argument: ``InteractPlugin<Crosshair, State>``. This works like
an effect's state. The dispatcher creates a ``State`` for each interact instance
before ``createInstance()``, passing the ``Interact`` to its constructor if the
constructor takes one, and deletes it after ``destroyInstance()``.
``state(interact)`` returns it.

The pen actions all have the same arguments, which you can read as ``PenArgs``,
so ``penDown``, ``penMotion`` and ``penUp`` can share a function. For the key
actions, use ``KeyArgs``.

Sometimes an overlay needs to be redrawn even though none of the parameters it
is slaved to has changed, for example after a clip changes. The effect can ask
the host to redraw all of its overlays, from any thread, with
``Crosshair::instance().redrawOverlays(effect.handle())``.
``interactsOf(effect)`` returns the effect's current interact instances.

The same class works for an OpenGL (V1) overlay, set with
``setOverlayInteractV1()``, and for a parameter's custom interact, set with
the parameter's ``setInteractV1()``. Only the drawing differs: a V1 overlay
calls OpenGL directly instead of using ``Draw``. The entry point dispatches to
the class's single ``instance()``, so each parameter interact needs a separate
class. You can use a class template to define them:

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
  ``OfxException`` if it fails. In both cases, the exception's ``code()`` is
  the host's status.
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

A plugin can mix the wrappers with raw C calls.

**From a wrapper to C.** Every wrapper gives access to its C handle:
``handle()`` on ``ImageEffect``, ``ActionArgs``, ``Clip``, ``Image``,
``ImageMemory``, ``ParamSet``, the typed parameters, ``Interact``, ``Draw``,
``Mutex`` and ``PropertyAccessor``; ``propertySetHandle()`` on ``Clip`` and
the parameters; and ``data()`` on ``Memory``. You can also get the suites that
a wrapper uses: ``ImageEffect::effectSuite()``, ``propertySuite()`` and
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

Each of the Support library's example plugins has a counterpart that uses the
bindings, in ``openfx-cpp/examples/``. The counterparts were written afresh, so
their parameters and results can differ.

.. list-table::
   :header-rows: 1

   * - Support library
     - ``openfx-cpp/examples/``
   * - ``Basic``
     - ``gain-with-mask``
   * - ``ChoiceParams``
     - ``choice-params``
   * - ``Field``
     - ``interlaced-fields``
   * - ``Generator``
     - ``noise-generator``
   * - ``GPUGain``
     - ``gpu-gain``
   * - ``Invert``
     - ``invert``
   * - ``MultiBundle``
     - ``gamma-and-dot``
   * - ``PropTester``
     - ``param-types``
   * - ``Retimer``
     - ``retimer``
   * - ``Tester``
     - ``param-behaviour``
   * - ``Transition``
     - ``cross-fade``

When you port a plugin, you may see two differences in a host's log:

* An action that the plugin doesn't implement returns
  ``kOfxStatReplyDefault``, as the specification requires. For some actions,
  such as Load, CreateInstance and DestroyInstance, Support always returns
  ``kOfxStatOK``.
* The plugin fetches every standard suite that the host has in the Load
  action, including some that Support doesn't fetch, such as the draw and
  dialog suites.

Writing a host
--------------

The host side is a set of building blocks that you can use separately: a
property store with the property suite, plugin loading, the image effect model
with the image effect and parameter suites, overlays with the interact and draw
suites, and the generic suites. A C handle is a pointer to the corresponding
object, and each suite is a plain C struct, so you can replace any block with
your own (see `Taking the host side apart`_) and call C anywhere.

Your host decides where pixels are stored, which formats to negotiate, how to
use threads (see `Threads`_) and how the UI works. ``TestHost/`` in the OpenFX
tree is a complete example; its ``README.md`` and ``DESIGN.md`` explain its
design.

A host that uses all the blocks provides five things:

1. **A** ``Host``. Derive from ``openfx::host::Host``. Fill in its property
   set through the generated ``accessor()`` (``setName``, ``setLabel``,
   ``setSupportedPixelDepths``, ``setSupportedContexts``, the GPU support
   flags, the colour management style), and register the suites it offers:
   ``PropertySet::suite()``, ``effectSuite()``, ``paramSuite()``,
   ``interactSuite()`` and ``drawSuite()`` for overlays, and
   ``addDefaultSuites(suites())`` for memory, multithread, message, progress
   and timeline. Do all of this before loading any plugins.
2. **Plugin loading.** ``PluginBinary::load(path, host.ofx())`` loads a
   ``.ofx.bundle`` directory, a bare ``.ofx`` binary, or all the bundles in a
   directory and its subdirectories, and lists the plugins in each. If a binary
   has an ``OfxSetHost``, ``load()`` calls it first, with the host. If it returns
   ``kOfxStatFailed``, the binary is not for this host and is left out.
   ``standardPluginPaths()`` returns the standard search paths. Wrap a plugin in
   ``openfx::host::Plugin`` to drive it through ``setHost``, Load, Describe and
   DescribeInContext.
3. **An** ``EffectInstance`` **subclass.** Implement three pure virtuals:
   ``clipProperties()``, which returns the format and timing the host chooses
   for a clip; ``fetchImage()``, which returns a clip's image at a time and
   over a region; and ``releaseImage()``. Override ``makeClip()`` if your
   clips store pixels or other data, and ``abort()`` and
   ``clipRegionOfDefinition()`` if you need them. ``openfx::host`` provides
   the descriptors, the parameters and their animation, and the actions with
   their argument property sets.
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
  ``OfxException`` if the plugin fails, since the host can't continue without
  them.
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
``paramSetValue`` use for the effect's parameters. By default it returns the
default timeline's current time. Override it if your host has a separate time
for each viewer or instance. ``EffectBase::paramSetHandle()`` returns the
parameter set that ``getParamSet`` gives the plugin. The table in
`Taking the host side apart`_ says what else to change if you override either
function.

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
  out of range ``kOfxStatErrBadIndex``. A plugin may read or write an int
  property as a double and the reverse, but a double that an int can't hold
  returns ``kOfxStatErrValue``.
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

``Strings::setLifetime()`` sets how long the strings that the property and
parameter suites return stay valid. The choices are the lifetimes proposed in
OpenFX issue #273 (``ofxStringLifetime.h``):

* With the default, ``StringLifetime::Storage``, a property's string is a
  pointer into the host's own storage, valid until the value changes. A
  parameter's string is a copy for the calling thread.
* The strict lifetimes are for testing plugins. Each string is a copy, and
  reading it after it expires causes a fault.

The strings in the host's own property set always stay valid from load to
unload, so a host must not change them while a plugin is loaded.

The default multithread suite runs thread functions on a pool of threads, which
it keeps from one ``multiThread`` call to the next. Thread function 0 runs on the
calling thread, and each of the others runs on its own pool thread. They all run
at the same time, so they can wait for each other. If there aren't enough idle
threads, the pool starts more, so several host threads can call ``multiThread``
at once. For the string lifetimes, each thread function counts as an entry call.

Because thread function 0 runs on the calling thread, a plugin must not hold a
lock that its thread functions need while it calls ``multiThread``. To find a
plugin that does, call ``setMultiThreadMode(MultiThreadMode::Spawn)``. The
suite then starts new threads for every call, including one for thread
function 0, and joins them before it returns.

The pool's threads are joined when the program exits, except on Windows. There,
if the suites are built into a DLL, its static destructors run under the loader
lock, and joining a thread would deadlock, so the pool is never destroyed. A
host that unloads such a DLL must call ``stopThreadPool()`` first.

Threads
~~~~~~~

``PropertySet`` and ``Param`` have no locks. Several threads may read the same
property set or parameter at once, as long as nothing changes it at the same
time. The host must make sure that no thread changes a set or parameter, whether
through a plugin's call or its own code, while another thread reads it. In
practice, a host doesn't change parameters or instance properties while a render
or its thread functions can read them.

* These calls only read: the property suite's getters and
  ``propGetDimension``, and the parameter suite's ``paramGetHandle``,
  ``paramGetValue``, ``paramGetValueAtTime``, ``paramGetDerivative``,
  ``paramGetIntegral`` and key queries.
* If an instance's property set doesn't have a property, it reads the property
  from the descriptor. Changing a property on a descriptor can therefore affect
  every instance made from it.
* ``paramGetValue`` calls ``EffectBase::currentTime()``. If you override that
  function, make sure it can be called from any thread.

The specification lets a host call only these actions on a render thread:
BeginSequenceRender, Render, EndSequenceRender, IsIdentity, GetFramesNeeded,
GetRegionOfDefinition and GetRegionsOfInterest (see
:doc:`Thread and Recursion Safety <../Reference/ofxThreadSafety>`). In these
actions a plugin reads parameters with ``paramGetValueAtTime``, not
``paramGetValue``. It may change a parameter's value or keys only in
InstanceChanged or, for some of the calls, in an interact action; see the note on
each function in ``ofxParam.h``. The drivers build new argument sets for each
call, so a plugin can write to its outArgs without a lock.

If a host needs to change values on its main thread during a render, the
specification describes two ways to do it:

* Use a read/write lock around each suite call, so that reads can overlap each
  other but not a write. Each suite is a plain C struct, so a host can add the
  lock by wrapping the suites it registers.
* Render a separate instance that is kept up to date with the one the user
  edits. Many hosts do this.

The string-lifetime tracking (``Strings``) and the default multithread suite
do their own locking.

Taking the host side apart
~~~~~~~~~~~~~~~~~~~~~~~~~~

Each part of ``openfx/host/`` has its own header, and a host can use any of
them. The table shows what each part needs from the others, and what a host
must provide to replace it:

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
     - An ``OfxHost*``, for ``OfxSetHost``.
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

Most hosts will keep these parts and override virtual functions:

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

An ``OfxDrawContextHandle`` points to a ``DrawContext``. The base class enforces
the specification's rules: it allows calls only during a Draw action, checks
their arguments, and keeps the current colour, line width and stipple. It calls
the ``on...()`` virtuals to do the drawing, which is up to the host.

The test host's versions of these classes are in ``TestHost/src/``:

* ``RecordingDrawContext`` (``DrawRecorder.h``) records each draw call and can
  rasterise the result.
* ``testhost::EffectInstance``, ``TestClip`` and ``TestImage`` (``Effect.h``)
  store the pixel buffers.
* ``Overlay`` and ``CountingInteractInstance`` (``Interact.h``) run a scripted
  overlay session.
* ``Host.cpp`` sets the host's identity and registers its suites.

Mixing the host side with C calls
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A C handle is a pointer to the corresponding ``openfx::host`` object.
``handle()`` returns an object's handle, even if the object is const, and the
static ``from(handle)`` returns the object for a handle. These classes have
both: ``PropertySet``, ``EffectBase`` (a descriptor or instance, for
``OfxImageEffectHandle``), ``Clip``, ``Image`` (a ``PropertySet``, whose
handle is the image's property set), ``ParamSet``, ``Param``, ``InteractBase``
(for ``OfxInteractHandle``) and ``DrawContext``. ``Host::ofx()`` returns the
``OfxHost*`` to give a plugin. ``from()`` is an unchecked cast, so use it only
on a handle that came from one of these objects.

The suites are plain C structs of function pointers: ``PropertySet::suite()``,
``effectSuite()``, ``paramSuite()``, ``interactSuite()``, ``drawSuite()``,
``memorySuite()``, ``multiThreadSuite()``, ``messageSuiteV1()`` and ``V2()``,
``progressSuiteV1()`` and ``V2()``, and ``timeLineSuite()``. Host code can
call them directly or return them from its own ``fetchSuite``. A host that has
its own version of a suite can also pass calls on to these suites, for handles
that belong to ``openfx::host``.

Host code reads and writes a property set with ``PropertySet``'s own
functions (``set``, ``getInt``, ``getDouble``, ``getString``, ``define``), or
through the C suite with ``PropertyAccessor`` and the generated
``openfx::host::propsets`` classes over ``PropertySet::suite()``. To send a
plugin an action, call ``Plugin::call(action, handle, inArgs, outArgs)``,
which just calls the plugin's main entry, or
``EffectInstance::action(name, inArgs, outArgs)``, which adds the instance's
hooks and its CreateInstance tracking.

The host owns all of these objects. A plugin only has handles to them.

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
``PropertyNotFoundException`` for a missing property (``kOfxStatErrUnknown``, or
``kOfxStatReplyDefault`` for a property that the host has no value for),
``ClipNotFoundException``, ``ImageNotFoundException``, and
``SuiteNotFoundException`` for a missing suite
(``kOfxStatErrMissingHostFeature``).

No exception may escape a function called through a C function pointer: a
plugin's ``setHost`` and main entry, an overlay's entry point, a thread
function passed to ``multiThread``, and each suite function and ``fetchSuite``
a host provides. ``openfx/ofxExceptions.h`` has three functions to help with
this. They never throw:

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

With MSVC, you can build both sides with ``/EHsc``. The ``c`` lets the compiler
assume that a function *declared* ``extern "C"`` never throws, so it may remove a
``catch`` around a direct call to one. That doesn't affect the host side, which
calls plugins only through function pointers. In your own code, don't rely on a
``catch`` around a direct call to an ``extern "C"`` function.

If you write your own C entry point that calls the wrappers, wrap its body
yourself:

.. code-block:: cpp

   OfxStatus myMainEntry(const char* action, const void* handle,
                         OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
     return openfx::callAtCBoundary(
         [&] { return handleAction(action, handle, inArgs, outArgs); });
   }

If your code can continue after a failure, catch the exception:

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
function, which may come from another version of the same library. This can
happen even with a header-only library, because it applies to inline
functions, templates and static members. The bindings are affected too: a
plugin that exports the ``Logger``'s symbols may change its host's log level
and handler instead of its own.

The C headers mark only the entry points, with ``OfxExport``, and leave the
visibility of everything else to the build. The bindings' headers do the same.
We recommend the following for a plugin's build, but the headers don't enforce
it. A host may choose differently, for example so that its own shared
libraries can share one copy of the bindings' state.

On macOS and Linux, link the plugin with a list of the symbols to export (an
exported-symbols list on macOS, a version script on Linux), so that nothing
else is exported. ``OfxSetHost`` is optional, so list it as a pattern; some
linkers report an error if a plain name isn't defined. Build the plugin with
``-fvisibility=hidden`` as well, so that the compiler treats the plugin's own
symbols as local. Hidden visibility isn't enough by itself: a plugin built
that way still exports the typeinfo of some libc++ types, and the symbols of
any static library that was built with default visibility.

With CMake, ``add_ofx_plugin()`` builds with hidden visibility and links with
that list. If you create the plugin target another way, call
``openfx_export_entry_points()`` on it. Both are in ``cmake/OpenFX.cmake``,
which ``find_package(openfx)`` includes when the package comes from Conan.

.. code-block:: cmake

   add_library(MyPlugin MODULE plugin.cpp)
   openfx_export_entry_points(MyPlugin)

With pcons 0.34 or later, set the plugin target's ``exported_symbols`` option:

.. code-block:: python

   plugin.set_option("exported_symbols", ["OfxGetNumberOfPlugins", "OfxGetPlugin", "OfxSetHost*"])

A Windows DLL exports only what is marked ``dllexport``, and ``OfxExport`` in
``ofxCore.h`` marks the entry points, so you don't need an export list there.
``openfx_export_entry_points()`` does nothing on Windows. With pcons, set
``exported_symbols`` only on other platforms, because pcons doesn't accept a
pattern on Windows.

Link a plugin's dependencies, such as fmt, spdlog or OpenCV, statically, and
build them with hidden visibility. If a dependency has to be a shared library,
put a private copy in the plugin's bundle, and find it through an
``@loader_path`` rpath on macOS or an ``$ORIGIN`` rpath on Linux.

On Windows, put the DLL beside the ``.ofx`` and give it a unique name. If the
process has already loaded a DLL of the same name, such as the host's copy,
Windows uses that one. Windows may not look beside the ``.ofx`` at all, depending
on how the host loads the plugin. To be sure of finding the DLL, load it yourself
by its full path.

Property access
---------------

``PropertyAccessor`` (``ofxPropsAccess.h``) reads and writes one property set
through the C property suite. ``get<id>()``, ``set<id>()``, ``getAll<id>()``,
``setAll<id>()`` and ``getStruct<id, S>()`` take a ``PropId``. The compiler
gets the property's name, type and dimension from the metadata, so code with a
wrong name or type doesn't compile. For a property with more than one type,
give the type too: ``get<PropId::OfxParamPropDefault, double>()``. The raw
calls take any property by name (see `Mixing the wrappers with C calls`_).

``getStruct<id, S>()`` reads a property of two, three or four numbers as a
struct with as many members, such as ``OfxPointD``, ``OfxRangeI`` or
``OfxRectD``, and ``set<id>()`` of such a struct writes it.
``getPointD<id>()``, ``getPointI<id>()``, ``getRectD<id>()`` and
``getRectI<id>()`` are shorthand for the most common structs.

After ``setAll<id>()``, a property of variable dimension has exactly the
values given. If it had more values before, ``setAll`` resets it first. You
can use this to shorten a choice parameter's list of options on an instance. A
string property's values may be passed as ``std::string``.

``exists<id>()`` and ``exists(name)`` check at run time whether the property
set has the property. Don't confuse them with ``prop::exists<id>()``, which
checks at compile time that ``id`` is declared in the metadata. That function
is for generic code; it doesn't look at a property set.

By default, every call throws an exception if it fails:
``PropertyNotFoundException`` if the set doesn't have the property
(``kOfxStatErrUnknown``), and ``OfxException`` with the suite's status for any
other failure. The message gives the property and the status. The accessor
doesn't log the failure. For a property that may be missing, see
`Missing properties`_.

Strings
~~~~~~~

``get<id>()``, ``getAll<id>()`` and the generated getters return string and
enum properties as ``openfx::CStringView`` (``ofxCStringView.h``), or a
``std::vector`` or ``std::array`` of them. With a plain ``const char*``,
``==`` compares addresses, so ``image.pixelDepth() == kOfxBitDepthFloat``
could be false even when the text matches. ``CStringView``'s ``==`` and ``!=``
compare the text, against a ``const char*``, ``std::string_view``,
``std::string`` or another ``CStringView``. Ordering also compares the text,
so you can sort ``CStringView`` objects or put them in a ``std::set``.

``CStringView`` converts implicitly to ``const char*`` and
``std::string_view``, so you can pass it straight to a C call or a
``string_view`` parameter. ``std::string(s)`` copies the text, and ``<<``
streams it, so ``openfx::format()`` and the ``Logger`` accept a
``CStringView``. ``std::format`` and fmt format it as a ``std::string_view``.
A ``CStringView`` is never null; if the host returns a null pointer, you get
``""``. Use ``c_str()`` for printf and other varargs functions, which can't
take a class type. The raw calls and the multi-type getter return the type you
ask for, so ``getRaw<const char*>(name)`` and ``get<id, const char*>()``
return a ``const char*``.

.. code-block:: cpp

   CStringView depth = image.pixelDepth();
   if (depth == kOfxBitDepthFloat)           // compares the text
     std::printf("%s\n", depth.c_str());     // varargs take the pointer
   std::string kept(depth);                  // a copy that outlives the image

A ``CStringView`` doesn't copy the string. The host owns the characters, and
may reuse the memory at the plugin's next suite call or when the action ends.
If you need the string for longer, copy it into a ``std::string``.

Under the strictest lifetime proposed, a string is valid only until the next
suite call that returns a string. Each getter is a suite call, so if you use
two host strings in one expression, or keep two results, the first may no
longer be valid:

.. code-block:: cpp

   if (src.pixelDepth() == dst.pixelDepth())          // the second read may end the first
     ...
   if (std::string(src.pixelDepth()) == dst.pixelDepth())   // safe: a copy, then a read
     ...
   if (src.depthEnum() == dst.depthEnum())            // safe: enums, not strings
     ...

To avoid this for the pixel depth and components, use the enum getters of
``Image`` and ``Clip``: ``depthEnum()`` and ``componentsEnum()``, and on ``Clip``
also ``unmappedDepthEnum()`` and ``unmappedComponentsEnum()``. The generated
accessors have them too, for each property set with those properties, such as
``propsets::OpenGLTexture`` for the texture that ``clipLoadTexture`` returns.

The enums cover every depth and component layout in the specification, including
half float and ``None``. For any other value, such as a host's own components,
the getter returns an empty ``std::optional``. Two different values that aren't
in the enum therefore compare equal; compare the strings to tell them apart.

If the dispatcher passes a string to a virtual function, such as the context in
``describeInContext``, the string is a copy that lasts until the function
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
object that doesn't throw if the property is missing, or if the set has the
property but it has no values. A host may do the latter if it doesn't know the
value yet. Writing or resetting a missing property does nothing. Reading a
property that is missing or has no values returns the fallback for the
property's type:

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

You can chain calls on the copy, as on the original:

.. code-block:: cpp

   bool overlays = host.soft().supportsOverlays();       // false on a host without it
   desc.soft().setPluginDescription("Gain").setVersionLabel("1.0");
   CStringView space = props.soft().get<PropId::OfxImageClipPropColourspace>();
   int pass = props.soft().getRaw<int>("com.example.Pass");

The copy still throws for any other failure, such as a bad handle, an index
past the property's last value or a value of the wrong type.

``PropertyAccessor``'s ``find<id>(index)`` and ``findRaw<T>(name, index)``
return a ``std::optional``, which is ``std::nullopt`` if the property is
missing or has no values. Use them if you need to tell that case from a
property whose value is the same as the fallback. To tell a missing property
from one with no values, call ``exists()``. Other failures throw, as with
``get``. The generated classes have no ``find``; use the ``PropertyAccessor``
returned by their ``props()``.

.. code-block:: cpp

   if (auto path = props.find<myhost::PropId::MyHostProjectPath>())
     openProject(*path);   // a property specific to MyHost

In general:

* Use the default, strict calls for a property that the set must have.
* Use ``soft()`` if the fallback value is good enough, for example for a
  capability that an older host doesn't know about, a property that a plugin
  doesn't have to set, or a host-specific property read in a different host.
* Use ``find()`` if you need to know that the property has no value.

A soft setter does nothing if the set doesn't have the property, and doesn't
tell you so. If you need to know, for example to do something else on a host
without the property, use the strict setter and catch
``PropertyNotFoundException``.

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

Accessor method names are derived from the property names:

* The ``Ofx``, the ``Prop`` and the object type are left out.
  ``kOfxImageClipPropConnected`` becomes ``connected()``, and
  ``kOfxImageEffectPropSupportedPixelDepths`` becomes
  ``supportedPixelDepths()`` and ``setSupportedPixelDepths()``.
* Other qualifiers stay, as in ``setOpenGLPixelDepth()`` for
  ``kOfxOpenGLPropPixelDepth``. The object type also stays if two properties in a
  set would otherwise get the same method (``type()`` and ``paramType()``).
* The names follow the ``#define``, which for a few properties differs from the
  string value. ``kOfxImageEffectPropProjectPixelAspectRatio`` is
  ``"OfxImageEffectPropPixelAspectRatio"``, and its methods are
  ``projectPixelAspectRatio()`` and ``setProjectPixelAspectRatio()``.
* A ``PropId`` is the ``#define`` without the ``k``, such as
  ``PropId::OfxImageEffectPropProjectPixelAspectRatio``.

In the generated headers, a comment above each property's methods gives its
``#define``, and its string value if different, so you can search for either.
The comment ends in "(optional)" if the property may be missing (see
`Missing properties`_).

The methods' types also come from the metadata:

* A property of variable dimension has a getter that takes an index and another
  that returns all values: ``supportedContexts(i)`` and
  ``supportedContextsAll()``.
* In a parameter type's own set, such as ``ParamDouble``, the default and the
  ranges have the parameter's value type: ``setDefaultValue(1.0)`` and
  ``defaultValueAll()``. ``ParamValue`` is for parameters of any type, so there
  you give the type in the call: ``defaultValue<double>(i)`` and
  ``defaultValueAll<double>()``.
* A property whose values form a point, a range, a rectangle or a colour uses the
  corresponding struct: ``OfxPointD``, ``OfxRangeD``, ``OfxRectI``,
  ``OfxRGBColourD`` and so on, as in ``renderScale()`` and
  ``setFrameRange({1, 100})``. The ``struct`` key of the property's ``@propdef``
  says which.

If a host has its own properties, it can list them in a YAML file and generate
their metadata in its own namespace with ``gen-props.py host-metadata``.
``PropertyAccessor`` then reads them by ``PropId``, like the standard properties:
``props.get<myhost::PropId::MyHostViewerProcess>()``. Other hosts don't have
these properties, so a plugin should read them through ``soft()`` or ``find()``.
The generated header also defines a C macro for each property, as the OFX headers
do:

.. code-block:: cpp

   #define kMyHostViewerProcess "com.example.myhost.ViewerProcess"

Each ``#define`` is guarded by ``#ifndef``, so the host's own C header can
define the macro first, and a ``static_assert`` checks that the two
definitions agree.
``openfx-cpp/examples/host-specific-props/`` has an example.

Logging
-------

``openfx/ofxLog.h`` is a small thread-safe logger with ``{}``-style formatting.

* ``Logger::debug``, ``info``, ``warn`` and ``error`` log a message. They never
  throw, so you can call them at a C boundary.
* ``Logger::setLevel()`` sets the lowest level to log. Messages below that level
  are not formatted. ``Logger::Level::Off`` turns logging off.
* ``Logger::logToFile`` sends the log to a file, which is useful in a host that
  discards its standard output.
  ``Logger::logToFileFromEnvironment("MYPLUGIN_LOG")`` does the same if that
  environment variable is set to a file path, and sets the level to debug.
* ``Logger::setLogHandler()`` sets a function to receive the messages. Passing
  ``nullptr`` restores the default handler, which writes to standard output.

At debug level, the plugin base classes log each action and the status it
returned. Each line includes the ID of the thread that logged it, in the same
form as the system's debugger. If a plugin exports only the OFX entry points, its
logger is separate from the host's (see `Symbol visibility`_). See
``openfx-cpp/include/openfx/README-logging.md`` for details.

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
``OFX_BUILD_OPENFX_CPP_TESTS`` builds the unit tests and the
host; the host tests also need ``BUILD_EXAMPLE_PLUGINS``, which the script
turns on. ``OFX_BUILD_OPENFX_CPP_CHECK`` adds an
``openfx-cpp-check`` target that compiles every header at C++17 and C++20,
along with the minimal plugin above. Both options are on by default, unless
OpenFX is a subdirectory of another CMake project.

pcons builds and runs the same tests, and adds clang-tidy and sanitizer
builds:

.. code-block:: sh

   uvx pcons BUILD_PLUGINS=1                # the test host and the plugin bundles
   uvx pcons -B build/pcons/release test    # the unit tests, and the host against the bundles
   uvx pcons -B build/pcons/tidy CLANG_TIDY=1      # clang-tidy alongside every compile
   uvx pcons -B build/pcons/asan SANITIZE=1 test   # ASan and UBSan

``TestHost/fuzz.py`` runs plugins in the test host with random settings, to
find assumptions that a plugin makes about its host.

Status
------

The bindings are a prerelease. They are complete enough to write a real filter or
host, but the interfaces may still change. Fields and field rendering are
supported through the generated properties and their enum getters. OpenGL (V1)
overlay interacts are supported through ``InteractPlugin`` and
``setOverlayInteractV1()``, but must call OpenGL directly to draw. These parts of
OpenFX have no wrappers yet:

* the OpenGL render suite (``renderDevice()`` covers GPU render through
  properties: Metal, CUDA and OpenCL)
* parametric parameters
* the dialog suite
* the OCIO and full colour management styles (basic and core are covered)

For those, call the C suites directly through ``SuiteContainer``. Register a
suite the headers don't know with ``OPENFX_DEFINE_SUITE`` (see `Suites`_).
