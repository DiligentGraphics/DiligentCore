// Headless Chrome can lose its WebGPU context between adapter discovery and
// device creation. Each attempt must start with a fresh adapter, before Wasm runs.
export async function retryWebGPUInitialization(initialize, {requestAdapter, isAdapterUnavailable, log = console.warn} = {}) {
    const maxAttempts = 20;
    const lostInstance = "A valid external Instance reference no longer exists.";
    // When the initializer owns adapter discovery too, require Chrome to
    // attribute the cancellation to requestDevice.
    const cancellation = requestAdapter ? lostInstance : `'requestDevice' on 'GPUAdapter': ${lostInstance}`;
    for (let attempt = 1; attempt <= maxAttempts; ++attempt) {
        if (attempt > 1)
            await new Promise(resolve => setTimeout(resolve, 250));

        const adapter = await requestAdapter?.();
        if (adapter === null) {
            if (attempt === maxAttempts)
                throw new Error(`No software WebGPU adapter is available after ${maxAttempts} attempts.`);
            log(`Software WebGPU adapter unavailable (attempt ${attempt}/${maxAttempts}); retrying...`);
            continue;
        }
        try {
            return await initialize(adapter);
        } catch (error) {
            const cancelled = error?.name === "OperationError" && error.message?.includes(cancellation);
            if (attempt === maxAttempts || (!cancelled && !isAdapterUnavailable?.(error)))
                throw error;
            const reason = cancelled ? "WebGPU device request cancelled" : "WebGPU adapter unavailable";
            log(`${reason} (attempt ${attempt}/${maxAttempts}); retrying...`, error.message);
        }
    }
}

export function requestSoftwareDevice(log, reportAdapter) {
    if (!navigator.gpu)
        throw new Error("WebGPU is not available.");

    return retryWebGPUInitialization(adapter => {
        const {vendor, architecture, description} = adapter.info;
        if (reportAdapter)
            reportAdapter({vendor, architecture, description});
        else
            log("WebGPU adapter:", vendor, architecture, description);

        // Match the interactive test page and native tests by requesting all
        // capabilities available on this adapter.
        const requiredLimits = {};
        for (const name in adapter.limits) {
            if (typeof adapter.limits[name] === "number")
                requiredLimits[name] = adapter.limits[name];
        }
        return adapter.requestDevice({requiredFeatures: Array.from(adapter.features), requiredLimits});
    }, {requestAdapter: () => navigator.gpu.requestAdapter({forceFallbackAdapter: true}), log});
}
