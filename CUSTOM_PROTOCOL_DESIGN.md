# Custom Protocol Support for MapLibre Native

## Overview

This document outlines the design for adding custom protocol support (`addProtocol`) to MapLibre Native, enabling developers to intercept resource requests and provide data from custom sources (e.g., Compose Resources, encrypted storage, custom databases).

## Goals

1. **Cross-platform support**: iOS, Android, Desktop (macOS, Linux, Windows)
2. **JS parity**: Match the `addProtocol` API from MapLibre GL JS
3. **Thread-safe**: Handle concurrent requests safely
4. **Memory-safe**: Proper lifecycle management
5. **Minimal overhead**: Only intercept matching URLs

## Current Architecture

### FileSource System

```
FileSourceManager (singleton)
    ├── FileSourceType::Asset      → AssetFileSource
    ├── FileSourceType::Database   → DatabaseFileSource
    ├── FileSourceType::FileSystem → LocalFileSource
    ├── FileSourceType::Network    → OnlineFileSource
    ├── FileSourceType::Mbtiles    → MBTilesFileSource
    ├── FileSourceType::Pmtiles    → PMTilesFileSource
    └── FileSourceType::ResourceLoader → ResourceLoaderFileSource (proxy)
```

### Key Classes

- `FileSource`: Abstract base class for all resource providers
- `FileSourceManager`: Singleton that manages FileSource instances and factories
- `Resource`: Describes a resource request (URL, kind, priority, etc.)
- `Response`: Contains response data or error

### Request Flow

```
Map requests resource
    → ResourceLoaderFileSource::request()
        → Determines appropriate FileSource based on URL scheme
        → Delegates to OnlineFileSource, AssetFileSource, etc.
        → Returns Response via callback
```

## Proposed Design

### Option A: New FileSourceType for Custom Protocols

Add a new `FileSourceType::Custom` that routes to a user-provided handler.

```cpp
// file_source.hpp
enum FileSourceType : uint8_t {
    // ... existing types ...
    Custom  // NEW: For custom protocol handlers
};
```

**Pros**: Fits existing architecture
**Cons**: Limited to one custom handler, inflexible

### Option B: Protocol Handler Registry (Recommended)

Create a separate registry for protocol handlers that the ResourceLoader consults.

```cpp
// New file: include/mbgl/storage/protocol_handler.hpp

namespace mbgl {

/// Token passed to handlers to support cooperative cancellation.
/// The handler should periodically check isCancelled() during long-running work.
class CancellationToken {
public:
    /// Returns true if the request has been cancelled by MapLibre
    bool isCancelled() const noexcept;

    // Non-copyable, movable
    CancellationToken(CancellationToken&&) noexcept = default;
    CancellationToken& operator=(CancellationToken&&) noexcept = default;

private:
    friend class CancellationTokenSource;
    explicit CancellationToken(std::shared_ptr<std::atomic<bool>> flag);
    std::shared_ptr<std::atomic<bool>> cancelled_;
};

/// Internal: created by ResourceLoader to signal cancellation to a handler
class CancellationTokenSource {
public:
    CancellationTokenSource();
    CancellationToken token() const;
    void cancel();
private:
    std::shared_ptr<std::atomic<bool>> flag_;
};

class ProtocolHandler {
public:
    virtual ~ProtocolHandler() = default;

    /// Check if this handler can process the given URL
    virtual bool canRequest(const std::string& url) const = 0;

    /// Process the request and return response data.
    /// Called on a background thread - must be thread-safe.
    /// @param resource  The full Resource object (URL, kind, priority, etc.)
    /// @param cancel    Token to check for cooperative cancellation
    virtual Response request(const Resource& resource,
                             const CancellationToken& cancel) = 0;
};

class ProtocolHandlerManager {
public:
    static ProtocolHandlerManager* get() noexcept;

    /// Register a protocol handler for a scheme.
    /// If a handler is already registered for the scheme, it is replaced.
    /// Later registrations take priority when multiple handlers match.
    void addProtocol(const std::string& scheme, std::shared_ptr<ProtocolHandler> handler);

    /// Unregister a protocol handler
    void removeProtocol(const std::string& scheme);

    /// Find handler for URL (returns nullptr if none).
    /// When multiple handlers could match, the most recently registered one wins.
    std::shared_ptr<ProtocolHandler> handlerForURL(const std::string& url) const;
};

} // namespace mbgl
```

**Pros**:

- Multiple protocols can be registered
- Clean separation from FileSource
- Easy to add/remove at runtime

**Cons**:

- New abstraction to maintain

### Integration with ResourceLoader

Modify `ResourceLoaderFileSource` to check custom protocols first:

```cpp
// In resource_loader.cpp
std::unique_ptr<AsyncRequest> ResourceLoaderFileSource::request(
    const Resource& resource, Callback callback) {

    // Check custom protocols first
    if (auto handler = ProtocolHandlerManager::get()->handlerForURL(resource.url)) {
        auto cts = std::make_shared<CancellationTokenSource>();
        auto request = scheduleCustomRequest(resource, handler, cts->token(), callback);

        // When the returned AsyncRequest is destroyed (cancelled),
        // signal the CancellationToken so the handler can abort early.
        return std::make_unique<CancellableCustomRequest>(std::move(request), cts);
    }

    // Fall back to existing logic
    return existingRequestLogic(resource, callback);
}
```

### CancellableCustomRequest Wrapper

```cpp
/// Wraps a custom protocol async request, triggering cancellation on destruction.
class CancellableCustomRequest : public AsyncRequest {
public:
    CancellableCustomRequest(std::unique_ptr<AsyncRequest> inner,
                              std::shared_ptr<CancellationTokenSource> cts)
        : inner_(std::move(inner)), cts_(std::move(cts)) {}

    ~CancellableCustomRequest() override {
        cts_->cancel();   // signal the handler to stop
        inner_.reset();   // then release the underlying request
    }

private:
    std::unique_ptr<AsyncRequest> inner_;
    std::shared_ptr<CancellationTokenSource> cts_;
};
```

## Platform-Specific APIs

### C++ Core API

```cpp
// Register a custom protocol
ProtocolHandlerManager::get()->addProtocol("myscheme",
    std::make_shared<MyProtocolHandler>());

// Use in style
// "glyphs": "myscheme://fonts/{fontstack}/{range}.pbf"
```

### Android (Kotlin/Java)

```kotlin
interface ProtocolHandler {
    fun canRequest(url: String): Boolean
    fun request(url: String, kind: ResourceKind): ProtocolResponse?
}

data class ProtocolResponse(
    val data: ByteArray,
    val etag: String? = null,
    val modified: Long? = null,
    val expires: Long? = null
)

// Usage
mapView.addProtocol("compose-resource") { url ->
    val path = url.removePrefix("compose-resource://")
    ProtocolResponse(Res.readBytes(path))
}
```

### iOS (Swift/Objective-C)

```swift
@objc protocol MLNProtocolHandler {
    func canRequest(url: String) -> Bool
    func request(url: String, kind: MLNResourceKind) -> MLNProtocolResponse?
}

struct MLNProtocolResponse {
    let data: Data
    let etag: String?
    let modified: Date?
    let expires: Date?
}

// Usage
mapView.addProtocol("compose-resource") { url in
    let path = url.replacingOccurrences(of: "compose-resource://", with: "")
    return MLNProtocolResponse(data: Bundle.main.data(forResource: path))
}
```

### Desktop (via JNI for maplibre-compose)

The desktop implementation uses JNI bindings. Add:

```kotlin
// Kotlin side
object ProtocolHandlerRegistry {
    private val handlers = mutableMapOf<String, ProtocolHandler>()

    fun addProtocol(scheme: String, handler: ProtocolHandler) {
        handlers[scheme] = handler
        nativeAddProtocol(scheme)
    }

    // Called from C++ via JNI
    @JvmStatic
    fun handleRequest(url: String): ByteArray? {
        val scheme = url.substringBefore("://")
        return handlers[scheme]?.request(url)
    }

    private external fun nativeAddProtocol(scheme: String)
}
```

```cpp
// C++ JNI side
class JniProtocolHandler : public ProtocolHandler {
    std::string scheme;
public:
    bool canRequest(const std::string& url) const override {
        return url.rfind(scheme + "://", 0) == 0;
    }

    Response request(const Resource& resource) override {
        JNIEnv* env = getJNIEnv();
        jbyteArray data = callJavaHandler(env, resource.url);
        // Convert to Response
    }
};
```

## Threading Considerations

1. **Registration**: Must happen on main thread
2. **Handler calls**: May happen on background thread - handlers must be thread-safe
3. **Callback delivery**: Must be on original requesting thread (MapLibre handles this)

## Memory Management

1. Handlers are stored as `shared_ptr` to ensure lifetime
2. JNI: Use weak global refs for Java callbacks to allow GC
3. iOS: Use `__weak` references where appropriate

## Migration from Closed PR #3665

The closed PR had similar goals but was closed due to:

1. Stale branches
2. Memory safety concerns (addressed above with shared_ptr)
3. Thread safety concerns (addressed with clear threading model)

Key differences in this design:

- Separate `ProtocolHandlerManager` instead of modifying `FileSourceManager`
- Clearer ownership model with `shared_ptr`
- Explicit threading documentation

## Implementation Plan

### Phase 1: Core C++ Implementation

1. Add `ProtocolHandler` and `ProtocolHandlerManager` classes
2. Integrate with `ResourceLoaderFileSource`
3. Add unit tests

### Phase 2: Android Implementation

1. Add JNI bindings for protocol handler
2. Create Kotlin API
3. Add integration tests

### Phase 3: iOS Implementation

1. Add Objective-C++ wrappers
2. Create Swift API
3. Add integration tests

### Phase 4: Desktop Implementation

1. Extend JNI bindings for desktop
2. Test with maplibre-compose

### Phase 5: Documentation & Examples

1. Update documentation
2. Add example implementations
3. Migration guide from workarounds

## Example Usage: Compose Resources

```kotlin
// In maplibre-compose
mapView.addProtocol("compose-resource") { url ->
    val path = url.removePrefix("compose-resource://")
    runBlocking {
        Res.readBytes(path)
    }
}

// In style JSON
{
  "glyphs": "compose-resource://fonts/{fontstack}/{range}.pbf",
  "sprite": "compose-resource://sprites/basic",
  "sources": {
    "local": {
      "type": "vector",
      "tiles": ["compose-resource://tiles/{z}/{x}/{y}.pbf"]
    }
  }
}
```

## Resolved Design Decisions

1. **Handlers receive the full `Resource` object** — This gives handlers access to URL, kind, priority, headers, and cache metadata. Platform-specific APIs (Kotlin, Swift) can expose a simplified subset.
2. **Cooperative cancellation via `CancellationToken`** — Handlers receive a token to check periodically. MapLibre signals cancellation when the `AsyncRequest` is destroyed (e.g., map view torn down, tile no longer needed). See _Integration with ResourceLoader_ above.
3. **Last-registered-wins priority** — When multiple handlers match a URL's scheme, the most recently registered handler is used. The `addProtocol` call for an existing scheme replaces the previous handler.

## Open Questions

1. **Async handlers:** Should we support async handlers (returning a Future/Promise) in addition to the synchronous `request()` method? For MVP, synchronous is simpler; async can be added later as an optional overload.
2. **Streaming support:** The current `Response` object assumes a complete payload. Should we support incremental/streaming responses for large resources (e.g., large MBTiles)? This is a post-MVP concern.

## References

- [Issue #3562: Allow registering custom URL schemes](https://github.com/maplibre/maplibre-native/issues/3562)
- [Closed PR #3665: Adding support for custom protocols](https://github.com/maplibre/maplibre-native/pull/3665)
- [MapLibre GL JS addProtocol](https://maplibre.org/maplibre-gl-js/docs/API/functions/addProtocol/)
