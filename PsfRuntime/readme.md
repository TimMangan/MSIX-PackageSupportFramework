# PSF Runtime
The PSF Runtime serves several purposes. 
* It provides an intercept for detouring `CreateProcess` like calls to ensure that:
* * Any child process will run inside the container, along with grandchildren.
* * Any child process gets the PSF Runtime injected into it. 
* * If requested, child processes of the created process are terminated upon completion of the created process. 
* Currently Disabled: It provides an intercept for detouring `SetDllDirectory` and `AddDllDirectory[A/W]` to fix up path information.
* It is responsible for loading and parsing the `PsfConfig.json` DOM as well as loading any configured fixup dlls for the current executable. 
* Finally, it exposes a set of utility functions collectively referred to as the "PSF Framework" for use by the individual fixup dlls. This includes helpers for interop with the Detours library, functions for querying information about the current package/app id, and a set of functions for querying information from the `PsfConfig.json` DOM. See [psf_runtime.h](../include/psf_runtime.h) for a more complete idea of this API surface as well as [psf_config.h](../include/psf_config.h) for an idea of how the JSON data is exposed.

## Processes to be fixed up
To ensure that all processes that require fixups are handled, PsfRuntime intercepts the processes creation API CreateProcess.  
Ultimately, this covers cases of calls to CreateProcess by the PsfLauncher, 
but also CreateProcess, StartProcess, and some of the managed code and private implementations by the target application that must eventually call this API.

Generally, we want all such child processes to run inside the container, however there is an exception
for the case of a CONHOST process which may not.
Currently:
> * Most child processes will run inside the container by default and do not require fixing.
> * Some child processes do not supply the Extended information to request whether to run inside or not.  Except for excluded processes (Conhost currently)
> * we will add the extended information to the request to ensure it runs inside the container.
> * Some child processes do supply extended information, but don't request either inside or outside. These are currently not fixed up but should run inside.
> * Some child processes do supply extended information specifying either inside or outside.  These are also not adjusted currently.

## Fixup Loading
As mentioned above, one of the major responsibilities that the PSF Runtime has is loading the fixups that are configured for the current executable. E.g. for a configuration that looks something like:

```json
 {
     "processes": [
        {
            "executable": "ContosoApp",
            "fixups": [
                {
                    "dll": "ContosoFixup.dll"
                }
            ]
        }
    ]
}
```

And here is the xml form:

```xml
<processes>
    <process>
        <executable>ContosoApp</executable>
        <fixups>
            <fixup>
                <dll>ContosoFixup.dll</dll>
            </fixup>
        </fixups>
    </process>
</processes>
```

The PSF Runtime will load `ContosoFixup.dll` if the current executable name matches the regular expression `"ContosoApp"` (i.e. it must be an exact match for this example). Note that this pattern is missing the `".exe"` suffix. This is done because periods in regular expressions must be escaped, which in JSON requires a double back-slash to do so (i.e. `"name\\.exe"`), which complicates the configuration and harms readability.

When enumerating the list of fixup dll names, PSF Runtime will make two attempts to load the dll, each made relative to the package root:

> 1. First using the name exactly as it is given (e.g. `"ContosoFixup.dll"` in the example above)
> 1. If that fails, then it appends the current architecture bitness (`32` or `64`) to the end of the dll name (e.g. `"ContosoFixup64.dll"` if the current process is a 64-bit process) and attempts to load that

This is done to support applications that contain both 32 and 64-bit executables, but need the same fixups applied to both. This is why all of the inbox fixups produce binaries named `_____32.dll` and `_____64.dll` by default. This naming convention also carries over to executables to prevent naming conflicts.

> _NOTE: This naming scheme and functionality is taken from the Detours library, which has similar load/fallback logic, to be consistent_

Assuming the dll loads, the PSF Runtime calls `GetProcAddress`, expecting the two exports `PSFInitialize` and `PSFUninitialize`, treating failure the same as if the dll failed to load. Both functions are assumed to have the signature:

```c++
int (__stdcall *)() noexcept`
```

The PSF Runtime then calls `PSFInitialize` within a Detours transaction, failing out if the return value is non-zero (i.e. not `ERROR_SUCCESS`). Within the execution of `PSFInitialize`, the fixup dll is free to call `PSFRegister`, which in turn calls `DetourAttach`. Calling `PSFRegister` at any other time will fail. When the initialize procedure returns, the transaction is completed, committing any function detours set up by the fixup dll. When the PSF Runtime dll is being unloaded, it will enumerate the set of loaded fixups _in reverse order_, calling `PSFUninitialize`. At this point in time, the fixup dll is expected to call `PSFUnregister` for every prior call it made to `PSFRegister` (which calls `DetourDetach`) before getting unloaded to avoid later attempts to call back into an unloaded dll.

> **IMPORTANT: The exported names must _exactly_ match `PSFInitialize` and `PSFUninitialize`. This isn't automatic when using `__declspec(dllexport)` due to the "mangling" performed for 32-bit binaries**

> TIP: In most cases you can leverage the `PSF_DEFINE_EXPORTS` macro to define/export these functions for you with the correct names. See [here](../Authoring.md#fixup-loading) for more information

## Runtime Requirements
As a part of its initialization, the PSF Runtime queries information about its environment that it then caches for later use. A few examples include parsing the `PsfConfig.json`, caching the path to the package root, and caching the package name, among a couple other things. If any of these steps fail, e.g. because something is not present/cannot be found or any other failure, then the PSF Runtime dll will fail to load, which likely means that the process fails to start. Note that this implies the requirement that the application be running with package identity. There have been past conversations on adding support for a "debug" mode that works around this restriction (e.g. by using a fake package name, executable directory as the package root, etc.), but its benefit is questionable and has not yet been implemented.

## Targeted Intercepts
The following table lists the APIs are target for interception by this module, along with the purpose of the intercept.

| Area | Intercept | A/W flavors | Fix or Log only |
| --- | --- | ------ |
| Process Creation | CreateProcess | Yes | Fixup |
| Process Creation | CreateProcessAsUser | Yes | Fixup |
| Dll Search | AddDllDirectory | No | Fixup |
| Dll Search | GetDllDirectory | Yes | Logging only |
| Dll Search | RemoveDllDirectory | No | Logging only |
| Dll Search | SetDefaultDllDirectories | No | Fixup |
| Dll Search | SetDllDirectory | Yes | Logging only |
| COM | CLSIDFromProgID | No | Logging only |
| COM | CLSIDFromProgIDEx | No | Logging only |
| COM | CoCreateInstance | No | Logging only |
| COM | CoCreateInstanceEx | No | Logging only |
| COM | CoCreateInstanceFromApp | No | Logging only |
| COM | CoGetClassObject | No | Logging only |
| COM | CoGetObject | No | Logging only |
| COM | CoLoadLibrary | No | Logging only |
| COM | ProgIDFromCLSID | No | Logging only |
| COM | RoActivateInstance | No | Logging only |
| Pipes | CreateNamedPipeA | No | Logging only |
| Pipes | ConnectNamedPipe | No | Logging only |
| Pipes | CreatePipe | No | Logging only |
| Mailslot | CreateMailSlot | Yes | Logging only |
| Synchronization | CreateSemaphore | Yes | Logging only |
| Synchronization | CreateSemaphoreEx | Yes | Logging only |
| Synchronization | OpenSemaphoreW | No | Logging only |
| Synchronization | CreateMutex | Yes | Logging only |
| Synchronization | CreateMutexEx | Yes | Logging only |
| Synchronization | OpenMutexW | No | Logging only |

 All intercepts provide debug console port logging based on the PSF logging level set in the PsfConfig.json file. "Logging Only"" intercepts  do not impact functionality and typically need PSF logging set at the Debug_Maximum level to produce any logging.

## Example Situations

### Example 1: Add runtime to all child apps except console apps
Often an application package will have many different executable process, and it is tedious to repeat the same fixup dlls for every one of them.
Therefore it is very common to create the PsfConfig.json file processes section to inject the same configuration into any process running inside the container without having to list each of them by using the Regex wildcard string for the executable name.
However, there are situations where we don't want the injection:

* We wouldn't have PsfRuntime inject a PsfRuntime in a PsfLauncher (as it will load the runtime itself).
* We should not inject into any process that is going to be running outside of the container.
* We might not want to inject into console apps running inside the container.
* We need to identify processes that must run outside of this container, such as the modern notepad.exe which runs in it's own container.

If PsfRuntime's CreateProcess hook detects that the process config for the child process contains no fixups, it will skip injecting the launcher into that child process.  
In the example below, the child process `notme.exe` will not get PSF injections.
Yes

```json
 {
     "applications" [
         ...
     ],
 
    "processes": [
        {
          "executable": "^PsfLauncher.*"
        },        
        {
          "executable": ".*_PsfFtaCom.*"
        },
        {
          "executable": "^[Pp]ower[Ss]hell.*"
        },
        {
          "executable": "^notme.exe$"
        },
        {
          "executable": ".*[Nn]otepad.exe$"
          "nopsf": true
        }
        {
            "executable": ".*",
            "fixups": [
                {
                    "dll": "FileRedirectionFixup.dll",
                    config {
                        ...
                    }
                }
            ]
        }
    ]
}
```