#include <vector>

#include "../../src/gui/preview_image_budget.h"
#include "../../src/gui/viewer_resources.h"
#include "test_support.h"

std::vector<uint8_t> bitmap(unsigned width, unsigned height, size_t padding = 0) {
    std::vector<uint8_t> data(58 + padding, 0);
    auto put = [&](size_t offset, unsigned value) {
        for (unsigned n = 0; n < 4; ++n)
            data[offset + n] = static_cast<uint8_t>(value >> (8 * n));
    };
    data[0] = 'B';
    data[1] = 'M';
    put(2, static_cast<unsigned>(data.size()));
    put(10, 54);
    put(14, 40);
    put(18, width);
    put(22, height);
    data[26] = 1;
    data[28] = 24;
    return data;
}
std::vector<uint8_t> png(unsigned width, unsigned height) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IStream> stream;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = CreateStreamOnHGlobal(nullptr, TRUE, &stream);
    if (SUCCEEDED(hr))
        hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr))
        hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr))
        hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr))
        hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr))
        hr = frame->SetSize(width, height);
    auto format = GUID_WICPixelFormat8bppGray;
    if (SUCCEEDED(hr))
        hr = frame->SetPixelFormat(&format);
    std::vector<uint8_t> raw(size_t{width} * height, 0);
    if (SUCCEEDED(hr))
        hr = frame->WritePixels(height, width, static_cast<UINT>(raw.size()), raw.data());
    if (SUCCEEDED(hr))
        hr = frame->Commit();
    if (SUCCEEDED(hr))
        hr = encoder->Commit();
    STATSTG stat{};
    if (SUCCEEDED(hr))
        hr = stream->Stat(&stat, STATFLAG_NONAME);
    std::vector<uint8_t> result(static_cast<size_t>(stat.cbSize.QuadPart));
    ULONG read = 0;
    if (SUCCEEDED(hr))
        hr = stream->Seek({}, STREAM_SEEK_SET, nullptr);
    if (SUCCEEDED(hr))
        hr = stream->Read(result.data(), static_cast<ULONG>(result.size()), &read);
    TEST_CHECK(SUCCEEDED(hr) && read == result.size());
    return result;
}
int main() {
    {
        ost2pst::gui::WorkspaceBudget pool;
        pool.configure({512, 2, 1, 1024}, false);
        TEST_CHECK(pool.acquire(1, 2, {256, 1, 1, 512}));
        TEST_CHECK(!pool.acquire(2, 1, {200, 1, 1, 512}));
        pool.release_source(1);
        TEST_CHECK(pool.acquire(2, 1, {256, 1, 1, 512}));
        pool.configure({128, 1, 1, 512}, true);
        TEST_CHECK(!pool.acquire(1, 1, {1, 0, 0, 0}));
        pool.release(2, 1);
        TEST_CHECK(pool.usage().memory == 0);
    }
    using namespace ost2pst::gui;
    constexpr uint64_t gib = 1024ull * 1024 * 1024, mib = 1024ull * 1024;
    // 8 GiB target with 4 GiB available: the available value, not installed RAM.
    auto plan = viewer_resources(4 * gib, 8);
    TEST_CHECK(valid_resource_share(25) && valid_resource_share(50) && valid_resource_share(75));
    TEST_CHECK(!valid_resource_share(100) && !valid_resource_share(76) && !valid_resource_share(0));
    TEST_CHECK(plan.memory == gib && plan.threads == 4);
    TEST_CHECK(viewer_resources(2 * gib, 8).memory == 512 * mib);
    TEST_CHECK(viewer_resources(256 * gib, 64).memory == 1536 * mib);
    TEST_CHECK(viewer_resources(256 * gib, 64).threads == 8);
    TEST_CHECK(viewer_resources(gib, 2, 25, 25).threads == 1);
    TEST_CHECK(viewer_resources(4 * gib, 8, 50, 25).memory == 1536 * mib);
    TEST_CHECK(viewer_resources(4 * gib, 8, 25, 25).threads == 2);
    TEST_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    const uint8_t gif[]{'G', 'I', 'F', '8', '9',  'a',  1, 0, 1, 0,    0x80, 0, 0,    0, 0,
                        0,   255, 255, 255, 0x21, 0xf9, 4, 0, 0, 0,    0,    0, 0x2c, 0, 0,
                        0,   0,   1,   0,   1,    0,    0, 2, 2, 0x44, 1,    0, 0x3b};
    TEST_CHECK(preview_image_pixels(gif) == 1);
    auto pool = std::make_shared<PreviewImagePool>();
    PreviewImageBudget budget;
    budget.bind(pool);
    // Two frames on a 4096 x 4096 canvas exceed the animation limit. A
    // single frame fits. The cache must also reduce subsequent requests.
    auto animation = std::vector<uint8_t>(std::begin(gif), std::end(gif) - 1);
    animation[6] = animation[8] = 0;
    animation[7] = animation[9] = 16;
    animation.insert(animation.end(), std::begin(gif) + 19, std::end(gif));
    TEST_CHECK(preview_image_pixels(animation) > 32'000'000);
    for (int retry = 0; retry < 2; ++retry) {
        auto copy = animation;
        TEST_CHECK(budget.reserve("animation", copy.size()));
        TEST_CHECK(budget.validate_reader("animation", copy).empty());
        TEST_CHECK(copy.size() == sizeof(gif) && copy.back() == 0x3b);
        TEST_CHECK(preview_image_pixels(copy) == 4096ull * 4096);
        TEST_CHECK(pool->pixels == 4096ull * 4096 && pool->encoded == animation.size());
    }
    TEST_CHECK(!budget.validate("animation", animation).empty());
    auto truncated = animation;
    truncated.resize(sizeof(gif) - 2);
    TEST_CHECK(!retain_first_gif_frame(truncated));
    budget.clear();
    auto image = bitmap(1, 1, 3 * 1024 * 1024);
    TEST_CHECK(budget.reserve("large-file", image.size()));
    TEST_CHECK(budget.validate("large-file", image).empty());
    TEST_CHECK(pool->pixels == 1 && pool->encoded == image.size());
    TEST_CHECK(budget.reserve("large-file", image.size()));
    TEST_CHECK(budget.validate("large-file", image).empty() && pool->pixels == 1);
    auto huge = png(32001, 1000);
    TEST_CHECK(budget.reserve("huge", huge.size()));
    TEST_CHECK(budget.validate("huge", huge) == "preview.image_pixel_limit");
    budget.clear();
    TEST_CHECK(pool->pixels == 0 && pool->encoded == 0);
    // Production WIC probing reads dimensions without decoding this bitmap.
    auto max = png(8000, 4000);
    for (auto url : {"one", "two"}) {
        TEST_CHECK(budget.reserve(url, max.size()));
        TEST_CHECK(budget.validate(url, max).empty());
    }
    TEST_CHECK(budget.reserve("three", max.size()));
    TEST_CHECK(budget.validate("three", max) == "preview.image_pixel_limit");
    PreviewImageBudget second;
    second.bind(pool);
    for (auto url : {"four", "five"}) {
        TEST_CHECK(second.reserve(url, max.size()));
        TEST_CHECK(second.validate(url, max).empty());
    }
    PreviewImageBudget third;
    third.bind(pool);
    TEST_CHECK(third.reserve("six", max.size()));
    TEST_CHECK(third.validate("six", max) == "preview.image_pixel_limit");
    budget.clear();
    TEST_CHECK(third.validate("six", max).empty()); // switching mail releases its charge
    second.clear();
    third.clear();
    for (unsigned n = 0; n < 4; ++n)
        TEST_CHECK(budget.reserve(std::to_string(n), 16 * mib));
    TEST_CHECK(!budget.reserve("overflow", 1));
    budget.clear();
    TEST_CHECK(pool->pixels == 0 && pool->encoded == 0);
    CoUninitialize();
    return ost2pst::test::finish("viewer_resources_test");
}
