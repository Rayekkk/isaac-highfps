// Release versions. package.bat parses HIGHFPS_VERSION for the zip name; the log prints both.
//
// HIGHFPS_VERSION is this fork's own release. HIGHFPS_UPSTREAM_VERSION is the
// hunchcldev/isaac-highfps release it is based on, and it is what the DLL publishes into Lua
// as HIGH_FPS_VERSION, so the original Workshop companion keeps treating this DLL as that
// release instead of reporting an unknown version. HIGHFPS_VERSION goes out as HIGH_FPS_BUILD,
// which the Workshop item compares with the newest release it knows of.
#pragma once
#define HIGHFPS_VERSION "1.2.0"
#define HIGHFPS_UPSTREAM_VERSION "0.15.0"
