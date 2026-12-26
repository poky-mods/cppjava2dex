# JNI Integration Design

## 1. Goals and boundaries

Expose a small, stable, idiomatic API to Java/Kotlin Android applications while keeping all compiler logic in C++. No C++ class layout, STL container, or iterator crosses the JNI boundary. The JNI layer is a thin translation and lifetime-management shim.

```
Kotlin / Java app
    │  (NativeCompiler, CompilationProject, Diagnostic, CompilationResult)
    ▼
JNI bridge (native/src/jni/)
    │  opaque jlong handles + primitive/byte-array payloads
    ▼
C++ Compiler facade (native/include/compiler/Compiler.h)
```

## 2. Java/Kotlin API surface (target)

```kotlin
class NativeCompiler(context: Context) : AutoCloseable {
    fun createProject(config: CompilerOptions): CompilationProject
    fun resolveDependencies(project: CompilationProject, coords: List<String>,
                            progress: ProgressListener? = null): DependencyResult
    fun compile(project: CompilationProject,
                cancelToken: CancelToken? = null,
                progress: ProgressListener? = null): CompilationResult
}

class CompilationProject : AutoCloseable {
    fun addSource(relativePath: String, source: String)
    fun updateSource(relativePath: String, source: String)   // incremental edit
    fun removeSource(relativePath: String)
    fun setLanguageVersion(version: JavaVersion)             // JAVA_7/8/11/17
    fun addDependency(coordinate: String)
    fun diagnostics(): List<Diagnostic>
    fun dexFiles(): List<ByteArray>
}

data class Diagnostic(val severity: Int, val code: String, val path: String,
                      val line: Int, val column: Int, val message: String)
data class CompilationResult(val success: Boolean,
                             val diagnostics: List<Diagnostic>,
                             val dex: List<ByteArray>,
                             val stats: CompilationStats)
```

## 3. JNI function contract

| Native function | Responsibility |
|---|---|
| `nativeCreateCompiler(cacheDir: String)` | Returns handle to `CompilerRuntime` (owns cache path, handle registry) |
| `nativeDestroyCompiler(handle: jlong)` | Releases runtime and all child handles |
| `nativeCreateProject(runtime: jlong, optionsJson: jbyteArray)` | Creates `Compiler` with parsed options |
| `nativeDestroyHandle(handle: jlong)` | Generic release for project/result handles |
| `nativeAddSource(project: jlong, path: jbyteArray, text: jbyteArray)` | UTF-8 bytes in, no copy of Java string beyond conversion |
| `nativeUpdateSource(project: jlong, path: jbyteArray, text: jbyteArray)` | Incremental update + hash |
| `nativeRemoveSource(project: jlong, path: jbyteArray)` | Remove source + invalidate dependents |
| `nativeAddDependency(project: jlong, coord: jbyteArray)` | Register Maven coordinate |
| `nativeResolveDependencies(project: jlong)` | Blocking; cancellable via project token |
| `nativeCompile(project: jlong, cancelHandle: jlong, progressObj: jobject)` | Runs compilation; returns result handle or throws |
| `nativeGetDiagnosticsJson(result: jlong)` | Returns UTF-8 JSON byte array |
| `nativeGetDexCount(result: jlong)` / `nativeGetDex(result: jlong, index: jint)` | Retrieves generated DEX bytes |
| `nativeCreateCancelToken()` / `nativeCancel(token: jlong)` | Atomic cancellation |
| `nativeGetStatsJson(result: jlong)` | Timing, cache hits, file counts |

Naming uses `Java_com_cppjava2dex_nativebridge_NativeMethods_<fn>` with `RegisterNatives` in `JNI_OnLoad` for fast lookup and version checking.

## 4. Handle and memory management

- `HandleRegistry` maps `uint64_t` generation-tagged handles to `std::shared_ptr<void>` with type tags; generation counters prevent stale-handle reuse (ABA).
- All registry accesses guarded by `std::mutex`; handles are never dereferenced after release.
- `JNI_OnLoad` caches `JavaVM*`; each native thread attaches/detaches via `AttachCurrentThread`/`DetachCurrentThread` RAII helper.
- Local references are released promptly; global refs for progress/cancel callbacks use `NewGlobalRef` and `DeleteGlobalRef` in RAII guards.
- Java `byte[]` data is copied into `std::string` (UTF-8) at the boundary; results are copied back via `NewByteArray` + `SetByteArrayRegion`.
- Maximum native heap budget configurable (default 256 MB on mobile); exceeding it produces a structured diagnostic rather than an OOM crash.

## 5. Threading, cancellation, progress

- `nativeCompile` spawns a native worker thread (or uses a bounded native thread pool managed by `CompilerRuntime`) so the Java caller can return a `ListenableFuture`/coroutine.
- `CancelToken` (`std::atomic<bool>`) is checked at pass/file/block boundaries; cancellation returns `CANCELLED` status with partial diagnostics, not a Java exception.
- `ProgressSink` invokes a Java progress callback with `(phase, completed, total)`; callbacks are rate-limited (e.g., ≥50 ms apart) to avoid JNI overhead.
- `CompilerRuntime` destructor joins all worker threads before releasing handles.

## 6. Exception translation

No C++ exception may cross the JNI boundary. Every native entry point is wrapped in:

```cpp
extern "C" jlong JNICALL ...(JNIEnv* env, ...) {
  try { ... } catch (const CancellationException&) { ... }
    catch (const std::bad_alloc&) { ThrowJava(env, "OutOfMemoryError", ...); }
    catch (const std::exception& e) { ThrowJava(env, "CompilationException", e.what()); }
    catch (...) { ThrowJava(env, "RuntimeException", "unknown native error"); }
}
```

Compiler errors (syntax/type errors) are **not** C++ exceptions: they are returned as `Diagnostic` records in `CompilationResult`.

## 7. Android filesystem and packaging

- Cache directory comes from `Context.getCacheDir()`; Maven artifacts, class indexes, and incremental cache live under `<cacheDir>/cppjava2dex/` with atomic writes (write temp + rename).
- No dynamic loading of code, no `dex2oat` invocation, no temp executables — all compilation happens in-process.
- `.so` built via NDK CMake as `libcppjava2dex.so` for `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`, with `-Os`, `-fvisibility=hidden`, `-Wl,--gc-sections`.
- Network access requires `INTERNET` permission for Maven resolution; offline mode uses only cached artifacts and bundled Android stubs.

## 8. Security considerations

- Validate all Maven coordinates and paths to prevent path traversal in the cache.
- Verify artifact SHA-1 checksums and reject mismatches.
- Bound XML/JSON/ZIP expansion (zip-bomb protection: max entry count, max uncompressed size, max ratio).
- Bound network timeouts and response sizes.
