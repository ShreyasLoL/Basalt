# Genesis baseline

This is the historical starting record. Later build, runtime, browser, and security results are in the [release evidence](FINAL_REPORT.md).

Initial branch `main`, HEAD `76883efc3aab242843981b3a99640fd85a04c13d`. Index was empty. Existing unrelated changes included modified `.gitignore`, untracked `DESIGN.md`, `.agents/skills/`, `skills-lock.json`, `kraken/`, `docs/.mcp.json`, and the earlier preliminary `docs/architecture/` audit. Preserve them. No changes have been pushed.

Environment observed: CMake 4.3.1-msvc1, Clang 22.1.8 targeting Windows MSVC, Node 26.7.0, npm 11.19.0. Existing `build` cache indicates Ninja, Release, LLVM clang++; it is not a fresh build and its binaries cannot be assumed to match HEAD.

| Command | Actual result |
|---|---|
| `npm run typecheck` (frontend) | passed |
| `npm test` (frontend) | passed: 3 files, 31 tests |
| `npm run build` (frontend) | passed; generated `web/app` assets |
| `ctest --test-dir build -N` | 164 discovered in existing build |
| `ctest --test-dir build --output-on-failure` | 154 passed, 10 failed: HTTP server tests 155–163 and platform HTTP integration test 164. The integration test reported no HTTP response. Cause not established; binaries may be stale. |

Fresh isolated native build, fresh CTest, security checks, dependency checks, actual HTTP/MCP runtime, process inventory and browser screenshots have not been completed. Do not treat this as the completed Stage A baseline. Source-based architecture notes are in the explicitly preliminary `docs/architecture/` documents; their claims still require verification.

## Fresh build and socket verification

A fresh `build-genesis` Ninja Release build was configured with Visual Studio's `vcvars64.bat`, Clang 22.1.8 and explicit `FETCHCONTENT_SOURCE_DIR_*` paths to the existing local dependency sources; `cmake --build build-genesis --parallel 4` passed (87 build steps). This avoided a failed regeneration of the old build, whose disconnected Git update failed with an MSYS `NtCreateDirectoryObject` access error. Dependency integrity was not independently established by this build.

`ctest --test-dir build-genesis --output-on-failure` inside the sandbox: 164/182 passed; 18 HTTP-facing tests failed. The single `HttpServerTest.SameOriginGetSucceedsWithoutWildcardCors` passed when rerun outside the sandbox. The complete same command outside the sandbox passed **182/182**. The contrast identifies the sandbox environment as the likely reason for the HTTP failures; no product-code fix was made. Frontend results above are unchanged.

Fresh executable manual API/MCP inspection, security and dependency verification, browser inspection and full preliminary reading remain outstanding. No feature implementation or commit has yet been made.
