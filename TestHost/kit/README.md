<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<!-- Copyright OpenFX and contributors to the OpenFX project. -->
# OpenFX test kit

This kit holds two test tools from the OpenFX repository, for host and
plugin developers. `ofxtesthost` is a command-line host for testing a
plugin. `TestProps` is a plugin for testing a host: it reads every property
and parameter a host offers and reports what the host does.
`BUILD-INFO.txt` gives the commit that the tools were built from.

The kit also lets you try the string lifetimes proposed in
[OpenFX issue #273](https://github.com/AcademySoftwareFoundation/openfx/issues/273),
which define how long a string passed between a host and a plugin stays
valid. The rules are still under discussion and are not part of the
standard. Please report on the issue anything that breaks, or anything that
would be hard to support.

## The proposed rules

A *string* here is any `char*` the host returns from the property or
parameter suites, and the data of a bytes parameter's value. An *entry call*
is a call from the host into the plugin: an action, `setHost`, an interact's
action, or a multithread thread function. Each rule says how long a string
the host returns stays valid:

| Rule | Until |
|---|---|
| `entry-call` | the end of the entry call during which the string was returned, or a change to that value by the plugin |
| `same-value` | as `entry-call`, or the plugin reads the same value again on the same thread (the same property and index, or the same parameter at any time) |
| `next-call` | the plugin's next suite call on the same thread that returns a string, or the end of the entry call |

On a thread with no entry call in progress, such as a thread the plugin
started itself, a string lasts until the next suite call on that thread that
returns a string. Under every rule, a string read from the host's own
property set (the set that `setHost` gives the plugin) stays valid until the
plugin is unloaded. A string read from an image's property set expires when
the plugin releases the image. Also under every rule, a host copies any
string that the plugin passes to it before the call returns, rather than
keeping the plugin's pointer.

## What's in the kit

| Path | What it is |
|---|---|
| `bin/ofxtesthost` | The test host, for testing a plugin |
| `plugins/example-TestProps.ofx.bundle` | The test plugin, for testing a host |
| `plugins-asan/example-TestProps-asan.ofx.bundle` | The same plugin built with AddressSanitizer |
| `asan/` | The AddressSanitizer runtime that build needs |
| `config/ofxtest.toml` | A sample configuration file |

On macOS, files downloaded through a browser are quarantined and will not
run. Clear the quarantine once after unpacking:

```sh
xattr -dr com.apple.quarantine openfx-test-kit-macos-universal
```

On Windows the programs need the Microsoft Visual C++ 2015-2022
redistributable, which most machines already have.

## Testing a plugin

Run your plugin in `ofxtesthost`, which applies the `same-value` rule unless
`--string-lifetime` selects another:

```sh
bin/ofxtesthost /path/to/YourPlugin.ofx.bundle
bin/ofxtesthost --string-lifetime next-call /path/to/YourPlugin.ofx.bundle
```

The host describes the plugin, creates an instance, renders a 64x64 ramp
through it and unloads it. Under each rule, every string the host returns is
a copy in its own memory, and that memory is made inaccessible when the rule
says the string has expired. A plugin that reads a string after it expires
crashes at the read, and the host prints the plugin, the action and a
backtrace (on macOS and Linux; on Windows the process just ends). If a plugin
passes an expired string back to the host, for instance by setting a property
to that string, the host refuses the call with a warning. If the run
completes with no such output, the plugin respects that rule, at least on the
code paths this run took.

Try each rule, strictest first: `next-call`, `same-value`, `entry-call`. To
cover more of the plugin, use `--plugin ID` to pick one plugin from a bundle
that holds several, `--param NAME=VALUE` to set parameters (which also sends
InstanceChanged), `--frames 0-9` for a sequence, `--interact` with `--pen` and
`--draw` to drive an overlay, `--verbose` to trace every action, and
`--help` for the rest. `--dump-props` prints every property of the plugin's
descriptor, clips and params, including those the host gives a default, so
that you can compare two versions of a plugin with `diff`. Inputs can be PPM or PFM files (`--in`), and
`--out` writes the result.

## Testing a host

TestProps checks the host instead. Install
`plugins/example-TestProps.ofx.bundle` where your host finds plugins, or add
the `plugins` directory to `OFX_PLUGIN_PATH`. Edit `config/ofxtest.toml` to
choose the rule to check, then set `OPENFX_TEST_CONFIG` to the file's full
path in the environment your host starts in:

```sh
export OPENFX_TEST_CONFIG=/path/to/kit/config/ofxtest.toml
/path/to/YourHost
```

In the host, apply "C++ Property Tester" (in the "OFX Example (C++)" group)
to a clip, change the effect's parameters and render. TestProps logs every
property it reads; to see only the audit, set `log = "warning"`. If your
host discards its standard output, use `log-file`.

For each string the host returns, TestProps keeps a copy. When the rule lets
the string expire, TestProps checks that the host's string still reads the
same. Each mismatch is logged as an error that gives the property or
parameter, the action, and either what the memory holds instead or the fact
that the memory could not be read at all. When the plugin is unloaded, it
logs a summary:

```
string audit (same-value): 202 strings checked, 0 expired early, 0 kept by pointer
```

TestProps also passes each of its own string values to the host as a
temporary copy, which is made inaccessible as soon as the call returns. A host
that kept the pointer instead of copying the string crashes when it later
reads the string, inside the host's own code. A host that passes that pointer
back to the plugin is reported.

### With AddressSanitizer

The audit compares the string's bytes, so a host that frees a string too
early but leaves the memory unchanged can still pass. The AddressSanitizer
build of TestProps catches that as well: reading the freed string is
reported as a heap use after free, with the stack where the host freed the
string.

The host itself need not be built with AddressSanitizer, but on macOS and
Linux the host must be started with the sanitizer runtime already loaded. In
a host started without the runtime, the plugin doesn't just fail to load; it
stops the host. On Windows the runtime only needs to be somewhere the host
can find it, and without the runtime the plugin fails to load. Install
`plugins-asan/example-TestProps-asan.ofx.bundle` instead of the plain bundle
(both have the same plugin identifier, so don't install both), and start the
host with the runtime from the kit's `asan` directory:

- **macOS:** `DYLD_INSERT_LIBRARIES=/path/to/kit/asan/libclang_rt.asan_osx_dynamic.dylib /path/to/YourHost.app/Contents/MacOS/YourHost`.
  macOS ignores `DYLD_INSERT_LIBRARIES` for an app built with Apple's
  hardened runtime, as most shipping apps are, unless it has the
  `com.apple.security.cs.allow-dyld-environment-variables` entitlement.
- **Linux:** `LD_PRELOAD=/path/to/kit/asan/libasan.so.8 /path/to/YourHost`,
  giving the file in the kit's `asan` directory. Use the copy in the kit: it
  must come from the same compiler version that built the plugin.
- **Windows:** put `clang_rt.asan_dynamic-x86_64.dll` from the kit's `asan`
  directory next to the host's executable, or add that directory to `PATH`.

AddressSanitizer writes its reports to standard error;
`ASAN_OPTIONS=log_path=/tmp/asan` sends them to files instead.

## Configuration file

`ofxtesthost --config FILE` reads the `[host]` section of FILE, and sets
`OPENFX_TEST_CONFIG` to FILE for the plugins it loads. TestProps reads the
`[plugin]` section of the file given by `OPENFX_TEST_CONFIG`. Command-line
options override the file, and an unknown key produces a warning.

| Section | Key | Value |
|---|---|---|
| `[host]` | `string-lifetime` | `same-value` (the default), `entry-call`, `next-call`, or `storage` (no limit) |
| `[host]` | `log` | `debug`, `info`, `warning`, `error` or `off` |
| `[plugin]` | `string-audit` | `entry-call`, `same-value` or `next-call` |
| `[plugin]` | `string-audit-fail` | `true` to fail each action in which a string expired early, as well as logging it |
| `[plugin]` | `log` | `debug`, `info`, `warning`, `error` or `off` |
| `[plugin]` | `log-file` | a file to append the log to instead of standard output |
| `[plugin]` | `test-param-animation` | `false` to skip TestProps' keyframe test, which crashes some hosts' parameter suites |

## Reporting

Please post what you find on
[issue #273](https://github.com/AcademySoftwareFoundation/openfx/issues/273):
your host or plugin, the platform, the rule, and the log lines or backtrace.
A rule your software can't meet without a lot of work is as useful to hear
about as a crash.
