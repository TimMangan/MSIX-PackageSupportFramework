//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation. All rights reserved.
// Copyright (C) TMurgent Technologies, LLP. All rights reserved.
// Licensed under the MIT license. See LICENSE file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Microsoft Documentation on this API: https://docs.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea


#include <errno.h>
#include "FunctionImplementations.h"
#include <psf_logging.h>

#include "ManagedPathTypes.h"
#include "PathUtilities.h"
#include "DetermineCohorts.h"
#include "DetermineIlvPaths.h"


#ifdef _M_IX86
#pragma comment(linker, "/EXPORT:DeleteFileFixupAnsi_Fixup=impl::_DeleteFileFixup.ansi")  // A test to see if exporting these names helps ProcessMonitor stack traces.
#pragma comment(linker, "/EXPORT:DeleteFileFixupWide_Fixup=impl::_DeleteFileFixup.wide")  // A test to see if exporting these names helps ProcessMonitor stack traces.
#pragma comment(linker, "/EXPORT:WRAPPER_DELETEFILE=_WRAPPER_DELETEFILE.wide")
#else
#pragma comment(linker, "/EXPORT:DeleteFileFixupAnsi_Fixup=impl::DeleteFileFixup.ansi")  // A test to see if exporting these names helps ProcessMonitor stack traces.
#pragma comment(linker, "/EXPORT:DeleteFileFixupWide_Fixup=impl::DeleteFileFixup.wide")  // A test to see if exporting these names helps ProcessMonitor stack traces.
#pragma comment(linker, "/EXPORT:WRAPPER_DELETEFILE=WRAPPER_DELETEFILE.wide")
#endif

BOOL  WRAPPER_DELETEFILE(Json_Debug_Levels debugRequestLevel, std::wstring theDeletingFile, DWORD dllInstance)
{
    std::wstring LongDeletingFile = MakeLongPath(theDeletingFile);
    BOOL retfinal = impl::DeleteFileW(LongDeletingFile.c_str());
    
    if (retfinal == 0)
    {
        Log(debugRequestLevel, L"[%s%d] DeleteFile returns result FAILURE 0x%x on file '%s'", g_MfrModuleName, dllInstance, GetLastError(), LongDeletingFile.c_str());
    }
    else
    {
        Log(debugRequestLevel, L"[%s%d] DeleteFile returns result SUCCESS 0x%x on file '%s'", g_MfrModuleName, dllInstance, retfinal, LongDeletingFile.c_str());
    }
    return retfinal;
}


template <typename CharT>
BOOL __stdcall DeleteFileFixup(_In_ const CharT* pathName) noexcept
{
    DWORD dllInstance = ++g_InterceptInstance;


    auto guard = g_reentrancyGuard.enter();
    BOOL retfinal;
    try
    {
        if (guard)
        {
            std::wstring wPathName = widen(pathName);
            wPathName = AdjustSlashes(wPathName, dllInstance);

            LogString(LogLevel_DebugBasic, g_MfrModuleName, dllInstance, L"DeleteFileFixup for pathName", wPathName.c_str());


            wPathName = AdjustBadUNC(wPathName, dllInstance, L"DeleteFileFixup");

            Cohorts cohorts;
            DetermineCohorts(LogLevel_DebugIntermediate, wPathName, &cohorts, dllInstance, L"DeleteFileFixup");

            if (!MFRConfiguration.Ilv_Aware)
            {
                // This get is inherently a write operation in all cases.
                 Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Non ILV mode", g_MfrModuleName, dllInstance);

                switch (cohorts.file_mfr.Request_MfrPathType)
                {
                case mfr::mfr_path_types::in_native_area:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in native area case", g_MfrModuleName, dllInstance);
                    if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled &&
                        cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_local)
                    {
                        // try the request path, which must be the local redirected version by definition, and then a package equivalent
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            // Still do this to set attributes
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
#if IMPROVE_RETURN_ACCURACY
                            if (PathExists(cohorts.WsPackage.c_str()))
                            {
                                retfinal = FALSE;
                                SetLastError(ERROR_ACCESS_DENIED);
                                Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: Resetting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            }
#endif
                            return retfinal;
                        }
                        else
                        {
                            if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::excluded)
                            {
                                // The app made a request to delete a file using the native path, and that path is excluded from redirection.  So we will let the original call go through to delete the file in the native area.
                                Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: native/local/excluded Using requested path via passthru", g_MfrModuleName, dllInstance);
                            }
                            else if (PathExists(cohorts.WsPackage.c_str()))
                            {
                                retfinal = FALSE;
                                SetLastError(ERROR_ACCESS_DENIED);
                                Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: native/local/notExcluded/Exists Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                                return retfinal;
                            }
                            else
                            {
                                // There isn't such a file anywhere. 
                                retfinal = FALSE;
                                SetLastError(ERROR_FILE_NOT_FOUND);  // not important if PATH or FILE not found.
                                Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup:native/local/notExcluded/NotExists Setting return code to ERROR_FILE_NOT_FOUND.", g_MfrModuleName, dllInstance);
                                return retfinal;
                            }
                        }
                    }
                    else if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled &&
                        (cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_containerized ||
                            cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_if_package_vfs))
                    {
                        // try the redirected path, then package (via COW), then native (possibly via COW).
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
                            return retfinal;
                        }
                        else if (PathExists(cohorts.WsPackage.c_str()))
                        {
                            retfinal = FALSE;
                            SetLastError(ERROR_ACCESS_DENIED);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: enabled/containerizedOrPackageVFS/exits Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                        else if (cohorts.NativeIsValidOptionInScenario &&
                            PathExists(cohorts.WsNative.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsNative, dllInstance);
                            return retfinal;
                        }
                        else
                        {
                            // There isn't such a file anywhere.
                            return WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRequested, dllInstance);
                        }
                    }
                    break;
                case mfr::mfr_path_types::in_package_pvad_area:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in pvad area case", g_MfrModuleName, dllInstance);
                    if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled)
                    {
                        //// try the redirected path, then package (COW), then don't need native.
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
                            return retfinal;
                        }
                        else if (PathExists(cohorts.WsPackage.c_str()))
                        {
                            retfinal = FALSE;
                            SetLastError(ERROR_ACCESS_DENIED);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: pvad/enabled/exists Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                        else
                        {
                            // There isn't such a file anywhere.
                            retfinal = false;
                            SetLastError(ERROR_FILE_NOT_FOUND); // doesn't matter if path or file not found.
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: pvad/enabled/NotExists Setting return code to ERROR_FILE_NOT_FOUND.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                    }
                    break;
                case mfr::mfr_path_types::in_package_vfs_area:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in VFS area case", g_MfrModuleName, dllInstance);
                    if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled &&
                        cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_local)
                    {
                        // try the redirection path, then the package (COW).
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
                            return retfinal;
                        }
                        else if (PathExists(cohorts.WsPackage.c_str()))
                        {
                            retfinal = false;
                            SetLastError(ERROR_ACCESS_DENIED);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: vfs/local/exists Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                        else
                        {
                            // There isn't such a file anywhere.  
                            retfinal = false;
                            SetLastError(ERROR_FILE_NOT_FOUND); // not important if file or path
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: vfs/local/NotExists Setting return code to ERROR_FILE_NOT_FOUND.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                    }
                    else if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled &&
                        (cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_containerized ||
                            cohorts.map.RedirectionFlags == mfr::mfr_redirect_flags::prefer_redirection_if_package_vfs))
                    {
                        // try the redirection path, then the package (COW), then native (possibly COW)
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
                            return retfinal;
                        }
                        else if (PathExists(cohorts.WsPackage.c_str()))
                        {
                            retfinal = FALSE;
                            SetLastError(ERROR_ACCESS_DENIED);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: IfVfs/local/exists Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                        else if (cohorts.NativeIsValidOptionInScenario &&
                            PathExists(cohorts.WsNative.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsNative, dllInstance);
                            return retfinal;
                        }
                        else
                        {
                            retfinal = FALSE;
                            SetLastError(ERROR_FILE_NOT_FOUND);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: IfVfs/local/NotExists Setting return code to ERROR_FILE_NOT_FOUND.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                    }
                    break;
                case mfr::mfr_path_types::in_redirection_area_writablepackageroot:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in writablepackageroot area case", g_MfrModuleName, dllInstance);
                    if (cohorts.map.Valid_mapping == mfr::mfr_enabled_types::enabled)
                    {
                        // try the redirected path, then package (COW), then possibly native (Possibly COW).
                        if (cohorts.map.IsAnExclusionToRedirect == mfr::mfr_exclusion_types::not_excluded && 
                            PathExists(cohorts.WsRedirected.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsRedirected, dllInstance);
                            return retfinal;
                        }
                        else if (PathExists(cohorts.WsPackage.c_str()))
                        {
                            retfinal = FALSE;
                            SetLastError(ERROR_ACCESS_DENIED);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: alsoInPackage Setting return code to ERROR_ACCESS_DENIED.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                        else if (cohorts.NativeIsValidOptionInScenario &&
                            PathExists(cohorts.WsNative.c_str()))
                        {
                            retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, cohorts.WsNative, dllInstance);
                            return retfinal;
                        }
                        else
                        {
                            // There isn't such a file anywhere.
                            retfinal = FALSE;
                            SetLastError(ERROR_FILE_NOT_FOUND);
                            Log(LogLevel_DebugBasic, "[%s%d] DeleteFileFixup: nosuchfile Setting return code to ERROR_FILE_NOT_FOUND.", g_MfrModuleName, dllInstance);
                            return retfinal;
                        }
                    }
                    break;
                case mfr::mfr_path_types::in_redirection_area_other:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in redirection/other should fallthru case", g_MfrModuleName, dllInstance);
                    break;
                case mfr::mfr_path_types::is_Protocol:
                case mfr::mfr_path_types::is_DosSpecial:
                case mfr::mfr_path_types::is_Shell:
                case mfr::mfr_path_types::in_other_drive_area:
                case mfr::mfr_path_types::is_UNC_path:
                case mfr::mfr_path_types::unsupported_for_intercepts:
                case mfr::mfr_path_types::unknown:
                default:
                    Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Request was in all others should fallthru case", g_MfrModuleName, dllInstance);
                    break;
                }
            }
            else
            {
                // ILV prefers to delete in package when present
                Log(LogLevel_DebugMaximum, "[%s%d] DeleteFileFixup: Non ILV mode", g_MfrModuleName, dllInstance);
                std::wstring usePath = DetermineIlvPathForWriteOperations(LogLevel_DebugIntermediate, cohorts, dllInstance);
                // Local redirection prep not required for delete

                retfinal = WRAPPER_DELETEFILE(LogLevel_DebugBasic, usePath, dllInstance);
                return retfinal;
            }
        }
        else
        {
            Log(LogLevel_DebugBasic, L"[%s%d] DeleteFileFixup: Reentrancy guard is active or fileName is null, calling original DeleteFile", g_MfrModuleName, dllInstance);
        }
    }
    // Fall back to assuming no redirection is necessary if exception
    LOGGED_CATCHHANDLER_MIN(LogLevel_DebugBasic, g_MfrModuleName, dllInstance, L"DeleteFile")

    if (pathName != nullptr)
    {
        std::wstring LongDeletingFile = MakeLongPath(widen(pathName));
        retfinal =  impl::DeleteFile(LongDeletingFile.c_str());
    }
    else
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        retfinal = 0; //  impl::DeleteFile(pathName);
    }
    Log(LogLevel_DebugBasic, L"[%s%d] DeleteFileFixup returns 0x%x", g_MfrModuleName, dllInstance, retfinal);
    return retfinal;
}
DECLARE_STRING_FIXUP(impl::DeleteFile, DeleteFileFixup);
