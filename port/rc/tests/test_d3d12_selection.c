/* Fake DXGI for the production chooser and the call expressions in both renderers.
 * Run through test_d3d12_selection.py. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef int HRESULT;
typedef unsigned UINT;
typedef struct { uint32_t LowPart; int32_t HighPart; } LUID;
typedef enum { DXGI_GPU_PREFERENCE_MINIMUM_POWER = 1, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE } DXGI_GPU_PREFERENCE;
enum { CP_UTF8 = 65001, DXGI_ADAPTER_FLAG_SOFTWARE = 2 };
typedef unsigned D3D_FEATURE_LEVEL, D3D_SHADER_MODEL;
enum { D3D_FEATURE_LEVEL_11_0 = 0xB000, D3D_FEATURE_LEVEL_11_1 = 0xB100,
       D3D_FEATURE_LEVEL_12_0 = 0xC000, D3D_FEATURE_LEVEL_12_1 = 0xC100 };
enum { D3D12_FEATURE_FEATURE_LEVELS, D3D12_FEATURE_D3D12_OPTIONS, D3D12_FEATURE_SHADER_MODEL };
typedef struct {
    UINT NumFeatureLevels;
    const D3D_FEATURE_LEVEL* pFeatureLevelsRequested;
    D3D_FEATURE_LEVEL MaxSupportedFeatureLevel;
} D3D12_FEATURE_DATA_FEATURE_LEVELS;
typedef struct { int ResourceBindingTier, TypedUAVLoadAdditionalFormats; } D3D12_FEATURE_DATA_D3D12_OPTIONS;
typedef struct { D3D_SHADER_MODEL HighestShaderModel; } D3D12_FEATURE_DATA_SHADER_MODEL;
#define SUCCEEDED(hr) ((hr) >= 0)
#define FAILED(hr) ((hr) < 0)

typedef struct {
    wchar_t Description[32];
    unsigned VendorId, DeviceId, Flags;
    uint64_t DedicatedVideoMemory;
    LUID AdapterLuid;
} DXGI_ADAPTER_DESC1;
typedef struct adapter IDXGIAdapter1, IDXGIAdapter, IUnknown;
typedef struct factory IDXGIFactory4, IDXGIFactory6;
typedef struct device ID3D12Device;
struct adapter {
    const struct {
        HRESULT (*GetDesc1)(IDXGIAdapter1*, DXGI_ADAPTER_DESC1*);
        void (*Release)(IDXGIAdapter1*);
    } *lpVtbl;
    DXGI_ADAPTER_DESC1 desc;
};
struct factory {
    const struct {
        HRESULT (*QueryInterface)(IDXGIFactory4*, const void*, void**);
        HRESULT (*EnumAdapterByGpuPreference)(IDXGIFactory6*, UINT, DXGI_GPU_PREFERENCE, const void*, void**);
        HRESULT (*EnumAdapters1)(IDXGIFactory4*, UINT, IDXGIAdapter1**);
        HRESULT (*EnumWarpAdapter)(IDXGIFactory4*, const void*, void**);
        HRESULT (*EnumAdapterByLuid)(IDXGIFactory4*, LUID, const void*, void**);
        void (*Release)(IDXGIFactory6*);
    } *lpVtbl;
};
struct device {
    const struct {
        void (*GetAdapterLuid)(ID3D12Device*, LUID*);
        HRESULT (*CheckFeatureSupport)(ID3D12Device*, unsigned, void*, size_t);
    } *lpVtbl;
    LUID luid;
};

/* The real header passes interface IDs by address. */
static const int IID_IDXGIAdapter = 0, IID_IDXGIAdapter1 = 1, IID_IDXGIFactory6 = 2, IID_ID3D12Device = 3;
static HRESULT GetDesc1(IDXGIAdapter1* adapter, DXGI_ADAPTER_DESC1* out) { *out = adapter->desc; return 0; }
static void ReleaseAdapter(IDXGIAdapter1* adapter) { (void)adapter; }
static void ReleaseFactory(IDXGIFactory6* factory) { (void)factory; }
static const typeof(*((IDXGIAdapter1*)0)->lpVtbl) adapter_vt = { GetDesc1, ReleaseAdapter };
static IDXGIAdapter1 adapters[] = {
    { &adapter_vt, { L"Discrete", 0x10DE, 0x1234, 0, 8ull << 30, { 0x1234, 0x11 } } },
    { &adapter_vt, { L"Integrated", 0x8086, 0x5678, 0, 1ull << 30, { 0x5678, 0x22 } } },
    { &adapter_vt, { L"Basic Render Driver", 0x1414, 0x008C, 0, 0, { 0x008C, 0x33 } } },
};
static unsigned preference_count, warp_count, creation_count;
static int has_factory6 = 1, warp_adapter = 2;
static HRESULT QueryInterface(IDXGIFactory4* factory, const void* iid, void** out)
{
    assert(iid == &IID_IDXGIFactory6);
    *out = has_factory6 ? factory : NULL;
    return has_factory6 ? 0 : -1;
}
static HRESULT EnumAdapterByGpuPreference(IDXGIFactory6* factory, UINT i, DXGI_GPU_PREFERENCE preference,
                                           const void* iid, void** out)
{
    (void)factory;
    assert(iid == &IID_IDXGIAdapter1);
    preference_count++;
    if (i >= 2) return -1;
    *out = &adapters[preference == DXGI_GPU_PREFERENCE_MINIMUM_POWER ? 1 - i : i];
    return 0;
}
static HRESULT EnumAdapters1(IDXGIFactory4* factory, UINT i, IDXGIAdapter1** out)
{
    (void)factory;
    if (i >= 2) return -1;
    *out = &adapters[i];
    return 0;
}
static HRESULT EnumWarpAdapter(IDXGIFactory4* factory, const void* iid, void** out)
{
    (void)factory;
    assert(iid == &IID_IDXGIAdapter);
    warp_count++;
    *out = &adapters[warp_adapter];
    return 0;
}
static HRESULT EnumAdapterByLuid(IDXGIFactory4* factory, LUID luid, const void* iid, void** out)
{
    (void)factory;
    assert(iid == &IID_IDXGIAdapter1);
    for (size_t i = 0; i < sizeof adapters / sizeof adapters[0]; i++) {
        const LUID found = adapters[i].desc.AdapterLuid;
        if (luid.LowPart == found.LowPart && luid.HighPart == found.HighPart) {
            *out = &adapters[i];
            return 0;
        }
    }
    return -1;
}
static const typeof(*((IDXGIFactory4*)0)->lpVtbl) factory_vt = {
    QueryInterface, EnumAdapterByGpuPreference, EnumAdapters1, EnumWarpAdapter, EnumAdapterByLuid, ReleaseFactory
};
static void GetAdapterLuid(ID3D12Device* device, LUID* out) { *out = device->luid; }
static HRESULT CheckFeatureSupport(ID3D12Device* device, unsigned feature, void* out, size_t size)
{
    (void)device; (void)feature; (void)out; (void)size;
    return -1;
}
static const typeof(*((ID3D12Device*)0)->lpVtbl) device_vt = { GetAdapterLuid, CheckFeatureSupport };
static HRESULT D3D12CreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL level, const void* iid, void** out)
{
    static ID3D12Device device = { &device_vt, { 0, 0 } };
    assert(adapter && level == D3D_FEATURE_LEVEL_11_0 && iid == &IID_ID3D12Device);
    creation_count++;
    device.luid = adapter->desc.AdapterLuid;
    *out = &device;
    return 0;
}
static int WideCharToMultiByte(UINT cp, unsigned flags, const wchar_t* src, int srclen, char* dst, int dstlen,
                              const char* replacement, int* used_replacement)
{
    (void)cp; (void)flags; (void)srclen; (void)replacement; (void)used_replacement;
    return (int)wcstombs(dst, src, (size_t)dstlen);
}

#define _WIN32
#include "rsx_d3d12_device.h"
#undef _WIN32
#include "d3d12_calls.h"

int main(int argc, char** argv)
{
    assert(argc == 4);
    if (strcmp(argv[2], "fake-warp") == 0) warp_adapter = 1;
    if (strcmp(argv[2], "factory4") == 0) has_factory6 = 0;
    const unsigned expected_luid = (unsigned)strtoul(argv[3], NULL, 16);
    IDXGIFactory4 fixture = { &factory_vt };
    IDXGIFactory4* factory = &fixture;
    struct { ID3D12Device* dev; } g = { NULL };
    struct { ID3D12Device* device; } s_d3d = { NULL };
    const int live = strcmp(argv[1], "live") == 0;
    const int rc = live ? LIVE_CALL : BACKEND_CALL;
    const ID3D12Device* device = live ? g.dev : s_d3d.device;
    const char* force = getenv("RSX_D3D12_WARP");
    const int warp = force && strcmp(force, "1") == 0;
    if (rc != warp || warp_count != (unsigned) warp || creation_count != 1 ||
        preference_count != (warp || !has_factory6 ? 0u : 3u) ||
        !device || device->luid.LowPart != expected_luid) {
        fprintf(stderr, "Unexpected route or LUID: %d, %04X (wanted %04X), %u creation calls\n",
                rc, device ? device->luid.LowPart : 0, expected_luid, creation_count);
        return 1;
    }
    return 0;
}
