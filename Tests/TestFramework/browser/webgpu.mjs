const lostInstance = "A valid external Instance reference no longer exists.";

function isWebGPUInstanceLost(info) {
    return info.reason === "unknown" && info.message === lostInstance;
}

class WebGPUInstanceLost extends Error {}

function isCancelled(error, message = lostInstance) {
    return error?.name === "OperationError" && error.message?.includes(message);
}

function checkDeviceLoss(info) {
    if (!info) return;
    if (isWebGPUInstanceLost(info)) throw new WebGPUInstanceLost(info.message);
    throw new Error(`WebGPU device lost during initialization (${info.reason}): ${info.message}`);
}

// Chrome can fulfill requestDevice() with an already-lost device. Wait for
// the first queue response before starting Wasm or any native worker threads.
async function verifyDevice(device) {
    try {
        const loss = await Promise.race([device.lost, device.queue.onSubmittedWorkDone()]);
        checkDeviceLoss(loss);
    } catch (error) {
        // The queue callback can be cancelled before device.lost resolves.
        if (isCancelled(error)) throw new WebGPUInstanceLost(error.message);
        throw error;
    }
}

// Headless Chrome can lose its WebGPU context during startup. Each attempt
// must start with a fresh adapter, before any tests run.
export async function retryWebGPUInitialization(initialize, {requestAdapter, isAdapterUnavailable, log = console.warn} = {}) {
    const maxAttempts = 20;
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
            const cancelled = error instanceof WebGPUInstanceLost || isCancelled(error, cancellation);
            if (attempt === maxAttempts || (!cancelled && !isAdapterUnavailable?.(error)))
                throw error;
            const reason = cancelled ? "WebGPU initialization cancelled" : "WebGPU adapter unavailable";
            log(`${reason} (attempt ${attempt}/${maxAttempts}); retrying...`, error.message);
        }
    }
}

export function requestSoftwareDevice(log, reportAdapter) {
    if (!navigator.gpu)
        throw new Error("WebGPU is not available.");

    return retryWebGPUInitialization(async adapter => {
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
        const device = await adapter.requestDevice({requiredFeatures: Array.from(adapter.features), requiredLimits});
        try {
            await verifyDevice(device);
            return device;
        } catch (error) {
            device.destroy();
            throw error;
        }
    }, {requestAdapter: () => navigator.gpu.requestAdapter({forceFallbackAdapter: true}), log});
}

// Standalone executables own their page. If the device is lost while Wasm
// and its workers are loading, restart the same page once, before main().
export async function initializeWebGPUTest(module, {log, fail, reportAdapter, isReported}) {
    const device = await requestSoftwareDevice(log, reportAdapter);
    let runtimeInitialized = false;
    module.preinitializedWebGPUDevice = device;
    const {onRuntimeInitialized} = module;
    module.onRuntimeInitialized = function() {
        runtimeInitialized = true;
        onRuntimeInitialized?.call(this);
    };
    device.addEventListener("uncapturederror", event => fail(event.error));
    device.lost.then(info => {
        if (isReported() || info.reason === "destroyed") return;
        if (!runtimeInitialized && isWebGPUInstanceLost(info) && !location.search) {
            log("WebGPU instance lost while loading Wasm. Restarting the test page once.");
            module.noInitialRun = true;
            location.replace("?retry-webgpu");
            return;
        }
        fail(`WebGPU device lost (${info.reason}): ${info.message}`);
    });
}

// A modularized application owns the device and cleans it up if startup fails.
// Never dispose a newly created engine to retry: joining its workers can block
// the browser event loop that those same workers need to start.
export function initializeWebGPUModule(create, moduleOptions = {}, retryOptions) {
    return retryWebGPUInitialization(() => {
        let loss;
        async function prepareDevice(device) {
            await verifyDevice(device);
            device.lost.then(info => { loss = info; });
        }
        return create({
            ...moduleOptions,
            onRuntimeInitialized() {
                // Also catch a loss during Wasm loading, before engine creation.
                checkDeviceLoss(loss);
                moduleOptions.onRuntimeInitialized?.call(this);
            },
        }, prepareDevice);
    }, retryOptions);
}
