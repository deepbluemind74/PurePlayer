/*
 * PurePlayer.dll - Static LittleCMS2 (lcms2) ICC Color Profile -> D3D11 3D-LUT
 * Generates a 33x33x33 RGBA8 GPU Texture3D LUT for real-time monitor color
 * calibration in our Direct3D 11 pixel shader (register t1).
 */

#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <lcms2.h>

#define ICC_LUT_DIM 33
#define ICC_LUT_BYTES (ICC_LUT_DIM * ICC_LUT_DIM * ICC_LUT_DIM * 4)

static int build_lut_from_profile(cmsHPROFILE dst_prof, uint8_t* out_rgba) {
    if (!dst_prof || !out_rgba) return -1;
    cmsHPROFILE src_prof = cmsCreate_sRGBProfile();
    if (!src_prof) return -1;

    cmsHTRANSFORM xform = cmsCreateTransform(
        src_prof, TYPE_RGB_8,
        dst_prof, TYPE_RGB_8,
        INTENT_PERCEPTUAL, 0);
    cmsCloseProfile(src_prof);
    if (!xform) return -1;

    uint8_t in_rgb[ICC_LUT_DIM * 3];
    uint8_t out_rgb[ICC_LUT_DIM * 3];
    for (int b = 0; b < ICC_LUT_DIM; b++) {
        uint8_t bv = (uint8_t)((b * 255 + 16) / (ICC_LUT_DIM - 1));
        for (int g = 0; g < ICC_LUT_DIM; g++) {
            uint8_t gv = (uint8_t)((g * 255 + 16) / (ICC_LUT_DIM - 1));
            for (int r = 0; r < ICC_LUT_DIM; r++) {
                in_rgb[r*3 + 0] = (uint8_t)((r * 255 + 16) / (ICC_LUT_DIM - 1));
                in_rgb[r*3 + 1] = gv;
                in_rgb[r*3 + 2] = bv;
            }
            cmsDoTransform(xform, in_rgb, out_rgb, ICC_LUT_DIM);
            uint8_t* dst = out_rgba + ((b * ICC_LUT_DIM + g) * ICC_LUT_DIM) * 4;
            for (int r = 0; r < ICC_LUT_DIM; r++) {
                dst[r*4 + 0] = out_rgb[r*3 + 0];
                dst[r*4 + 1] = out_rgb[r*3 + 1];
                dst[r*4 + 2] = out_rgb[r*3 + 2];
                dst[r*4 + 3] = 255;
            }
        }
    }
    cmsDeleteTransform(xform);
    return 0;
}

int icc_build_3dlut_from_file(const char* utf8_path, uint8_t** out_buf) {
    if (!utf8_path || !*utf8_path || !out_buf) return -1;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return -1;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(fp); return -1; }
    void* raw = malloc((size_t)sz);
    if (!raw) { fclose(fp); return -1; }
    size_t nr = fread(raw, 1, (size_t)sz, fp);
    fclose(fp);

    cmsHPROFILE prof = cmsOpenProfileFromMem(raw, (cmsUInt32Number)nr);
    free(raw);
    if (!prof) return -1;

    uint8_t* lut = (uint8_t*)malloc(ICC_LUT_BYTES);
    if (!lut) { cmsCloseProfile(prof); return -1; }
    int rc = build_lut_from_profile(prof, lut);
    cmsCloseProfile(prof);
    if (rc < 0) { free(lut); return -1; }
    *out_buf = lut;
    return 0;
}

int icc_build_3dlut_from_mem(const void* data, size_t size, uint8_t** out_buf) {
    if (!data || size == 0 || !out_buf) return -1;
    cmsHPROFILE prof = cmsOpenProfileFromMem(data, (cmsUInt32Number)size);
    if (!prof) return -1;
    uint8_t* lut = (uint8_t*)malloc(ICC_LUT_BYTES);
    if (!lut) { cmsCloseProfile(prof); return -1; }
    int rc = build_lut_from_profile(prof, lut);
    cmsCloseProfile(prof);
    if (rc < 0) { free(lut); return -1; }
    *out_buf = lut;
    return 0;
}

/* Upload 33x33x33 RGBA8 3D-LUT into D3D11 Texture3D + SRV (called from video_d3d11.asm!) */
int icc_upload_d3d11_lut(void* d3d_dev_ptr, void** io_tex3d, void** io_srv, const uint8_t* lut_rgba) {
    if (!d3d_dev_ptr || !io_tex3d || !io_srv || !lut_rgba) return -1;
    ID3D11Device* dev = (ID3D11Device*)d3d_dev_ptr;

    if (*io_srv)   { ID3D11ShaderResourceView_Release((ID3D11ShaderResourceView*)(*io_srv)); *io_srv = NULL; }
    if (*io_tex3d) { ID3D11Texture3D_Release((ID3D11Texture3D*)(*io_tex3d)); *io_tex3d = NULL; }

    D3D11_TEXTURE3D_DESC td;
    ZeroMemory(&td, sizeof(td));
    td.Width = ICC_LUT_DIM;
    td.Height = ICC_LUT_DIM;
    td.Depth = ICC_LUT_DIM;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init;
    ZeroMemory(&init, sizeof(init));
    init.pSysMem = lut_rgba;
    init.SysMemPitch = ICC_LUT_DIM * 4;
    init.SysMemSlicePitch = ICC_LUT_DIM * ICC_LUT_DIM * 4;

    ID3D11Texture3D* tex = NULL;
    if (FAILED(ID3D11Device_CreateTexture3D(dev, &td, &init, &tex))) return -1;

    ID3D11ShaderResourceView* srv = NULL;
    if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource*)tex, NULL, &srv))) {
        ID3D11Texture3D_Release(tex);
        return -1;
    }

    *io_tex3d = tex;
    *io_srv = srv;
    return 0;
}
