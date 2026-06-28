"""GPU Monitor Server — exposes NVML GPU stats over HTTP."""

import time
from contextlib import asynccontextmanager

import uvicorn
from fastapi import FastAPI
from fastapi.responses import JSONResponse

import pynvml

# ---------------------------------------------------------------------------
# Cache
# ---------------------------------------------------------------------------

_cache: dict = {"data": None, "timestamp": 0.0}
CACHE_TTL = 1.0  # seconds

_nvml_initialized = False


def _query_all_gpus() -> list[dict]:
    """Query all GPUs via NVML, returning a list of stat dicts."""
    now = time.time()
    if _cache["data"] is not None and (now - _cache["timestamp"]) < CACHE_TTL:
        return _cache["data"]

    device_count = pynvml.nvmlDeviceGetCount()
    gpus = []

    for i in range(device_count):
        try:
            handle = pynvml.nvmlDeviceGetHandleByIndex(i)
            name = pynvml.nvmlDeviceGetName(handle)
            temp = pynvml.nvmlDeviceGetTemperature(handle, pynvml.NVML_TEMPERATURE_GPU)
            util = pynvml.nvmlDeviceGetUtilizationRates(handle)
            mem_info = pynvml.nvmlDeviceGetMemoryInfo(handle)
            power_draw = pynvml.nvmlDeviceGetPowerUsage(handle) / 1000.0  # mW → W
            power_limit = pynvml.nvmlDeviceGetEnforcedPowerLimit(handle) / 1000.0
            try:
                fan = pynvml.nvmlDeviceGetFanSpeed(handle)
            except pynvml.NVMLError:
                fan = None  # some GPUs don't expose fan speed

            gpus.append({
                "index": i,
                "name": name,
                "temp_c": temp,
                "gpu_util_percent": util.gpu,
                "mem_util_percent": util.memory,
                "mem_used_mb": round(mem_info.used / (1024 * 1024)),
                "mem_total_mb": round(mem_info.total / (1024 * 1024)),
                "power_draw_w": round(power_draw, 1),
                "power_limit_w": round(power_limit, 1),
                "fan_speed_percent": fan,
            })
        except pynvml.NVMLError:
            gpus.append({
                "index": i,
                "name": None,
                "temp_c": None,
                "gpu_util_percent": None,
                "mem_util_percent": None,
                "mem_used_mb": None,
                "mem_total_mb": None,
                "power_draw_w": None,
                "power_limit_w": None,
                "fan_speed_percent": None,
                "error": "query failed",
            })

    _cache["data"] = gpus
    _cache["timestamp"] = now
    return gpus


# ---------------------------------------------------------------------------
# FastAPI app
# ---------------------------------------------------------------------------

@asynccontextmanager
async def lifespan(app: FastAPI):
    global _nvml_initialized
    try:
        pynvml.nvmlInit()
        _nvml_initialized = True
    except pynvml.NVMLError:
        _nvml_initialized = False
    yield
    if _nvml_initialized:
        pynvml.nvmlShutdown()


app = FastAPI(title="GPU Monitor", lifespan=lifespan)


@app.get("/health")
async def health():
    return {"status": "ok"}


@app.get("/gpus")
async def gpus():
    if not _nvml_initialized:
        return JSONResponse(
            status_code=503,
            content={"error": "NVML init failed — no GPUs or driver not loaded"},
        )
    return _query_all_gpus()


@app.get("/summary")
async def summary():
    if not _nvml_initialized:
        return JSONResponse(
            status_code=503,
            content={"error": "NVML init failed — no GPUs or driver not loaded"},
        )

    gpu_list = _query_all_gpus()
    valid = [g for g in gpu_list if g.get("temp_c") is not None]

    if not valid:
        return JSONResponse(
            status_code=503,
            content={"error": "No GPUs responding"},
        )

    total_power = sum(g["power_draw_w"] for g in valid)
    avg_temp = sum(g["temp_c"] for g in valid) / len(valid)
    avg_util = sum(g["gpu_util_percent"] for g in valid) / len(valid)
    total_mem_used = sum(g["mem_used_mb"] for g in valid) / 1024.0
    total_mem_total = sum(g["mem_total_mb"] for g in valid) / 1024.0
    hottest = max(valid, key=lambda g: g["temp_c"])

    return {
        "total_power_w": round(total_power, 1),
        "avg_temp": round(avg_temp, 1),
        "avg_gpu_util": round(avg_util, 1),
        "total_mem_used_gb": round(total_mem_used, 1),
        "total_mem_total_gb": round(total_mem_total, 1),
        "gpu_count": len(gpu_list),
        "hottest_gpu_index": hottest["index"],
        "hottest_gpu_temp": hottest["temp_c"],
    }


if __name__ == "__main__":
    uvicorn.run(app, host="0.0.0.0", port=5555)
