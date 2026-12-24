# Native C++ Interfaces

## Design goals
- C++20 baseline, subject to the actual Android NDK/toolchain.
- Stable, versioned public API.
- No third-party types in public headers.
- Explicit ownership and lifetime.
- Structured errors; no exceptions across C ABI boundaries.
- Cancellation and bounded resource use for long-running tasks.
- Integer media ticks plus rational time base; avoid floating-point seconds as canonical timeline time.

## Core contracts
- **Result<T>:** value or structured error code/message.
- **TaskContext:** task ID, cancellation token, priority, resource budget and progress callback.
- **MediaTime:** integer ticks and rational time base.
- **Observation:** asset ID, start/end time, type, typed payload, confidence where meaningful, producer/model provenance and schema version.
- **EditPlan:** source asset references, clip ranges, destination tracks, ordering, transitions/effects, audio operations, diagnostics and approval requirements.

## Conceptual C++ API

This is an interface sketch, not compiled production code.

```cpp
namespace dxv {
struct TaskContext;
struct MediaTime;
template<class T> class Result;

struct AssetRef {
    std::string id;
};

struct Observation {
    AssetRef asset;
    MediaTime start;
    MediaTime end;
    std::string type;
    std::string payload_json;
    float confidence;
    std::string producer;
    std::uint32_t schema_version;
};

class IAnalysisTool {
public:
    virtual ~IAnalysisTool() = default;
    virtual std::string_view id() const noexcept = 0;
    virtual Result<std::vector<Observation>>
    analyze(const AssetRef&, const TaskContext&) = 0;
};

class IInferenceBackend {
public:
    virtual ~IInferenceBackend() = default;
    virtual Result<void> load_model(std::string_view model_id) = 0;
    virtual Result<void> unload_model(std::string_view model_id) = 0;
};
} // namespace dxv
```

## ABI and Android
Use a small versioned C ABI with opaque handles where stable binary compatibility is required. Keep C++ interfaces internal. JNI should be a thin host adapter, not the platform's core API.

## Threading
- No unbounded thread creation.
- Separate decode, inference and render resource budgets.
- Avoid concurrent loading of several large models on memory-constrained devices.
- Propagate cancellation through all pipeline stages.
- Do not invoke callbacks while internal locks are held.

Every public structure and serialized plan must carry a schema/API version.
