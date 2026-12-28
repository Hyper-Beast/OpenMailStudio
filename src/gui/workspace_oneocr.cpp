// Optional provider from the installed Snipping Tool's private WinRT metadata.
// Load its dependencies only in the picture worker. No model or library is bundled.
#include "workspace_ocr.h"
#include "preview_profile.h"
#include "worker_startup.h"
#include "workspace_ocr_bitmap.h"
#include "openmailstudio/msg/viewer_limits.h"
#include <shlobj.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>
#include <winrt/SnippingTool.Vision.h>
#include <mutex>
#include <numbers>

namespace openmailstudio::gui::ws {
namespace {
namespace vision = winrt::SnippingTool::Vision;
using Path = std::filesystem::path;

// One request at a time per app. Anonymous handles are inherited by this
// worker only. No image filenames, mailbox paths or text on disk.
struct Exchange {
    GUID directory;
    uint32_t size, width, height, length, count;
    bool success;
    wchar_t text[65536];
    OcrBox boxes[8192];
    uint8_t bytes[msg::viewer_limits::image_file];
};
struct Mapping {
    Exchange* data = nullptr;
    bool map(HANDLE h) {
        data = static_cast<Exchange*>(MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, sizeof(Exchange)));
        return data != nullptr;
    }
    ~Mapping() {
        if (data)
            UnmapViewOfFile(data);
    }
};

Path scratchRoot() {
    PWSTR path = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path));
    Path root(path);
    CoTaskMemFree(path);
    return root / L"Temp";
}

Path package(const wchar_t* family) {
    using namespace winrt::Windows::ApplicationModel;
    winrt::Windows::Management::Deployment::PackageManager manager;
    for (auto const& pkg : manager.FindPackagesForUser(L"", family)) {
        const auto kind = pkg.SignatureKind();
        if ((kind == PackageSignatureKind::Store || kind == PackageSignatureKind::System) &&
            !pkg.IsResourcePackage() && pkg.Status().VerifyIsOK() &&
            pkg.Id().Architecture() == winrt::Windows::System::ProcessorArchitecture::X64)
            return Path(pkg.InstalledLocation().Path().c_str());
    }
    throw winrt::hresult_class_not_available();
}

HMODULE load(const Path& file, DWORD extra = 0) {
    auto module = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | extra);
    if (!module)
        winrt::throw_last_error();
    return module; // Loaded only for the lifetime of the dedicated child.
}

HMODULE loadVision(GUID id) {
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))
        winrt::throw_last_error();
    wchar_t leaf[40]{};
    if (!StringFromGUID2(id, leaf, 40))
        throw winrt::hresult_invalid_argument();
    const auto dir = scratchRoot() / leaf;
    const auto source = package(L"Microsoft.ScreenSketch_8wekyb3d8bbwe") / L"SnippingTool";
    const auto runtime = package(L"Microsoft.VCLibs.140.00_8wekyb3d8bbwe");
    // Windows may allow reading installed package files but deny loading
    // them in place. Never reuse a copy or search PATH for dependencies.
    for (auto name : {L"SnippingTool.Vision.dll", L"oneocr.dll", L"onnxruntime.dll",
                      L"oneocr.onemodel"}) {
        if (!CopyFileW((source / name).c_str(), (dir / name).c_str(), TRUE))
            winrt::throw_last_error();
    }
    load(runtime / L"msvcp140_app.dll", LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    load(dir / L"onnxruntime.dll");
    load(dir / L"oneocr.dll");
    return load(dir / L"SnippingTool.Vision.dll");
}

winrt::Windows::Foundation::IActivationFactory factory(HMODULE module, winrt::hstring name) {
    using Activate = HRESULT(WINAPI*)(void*, void**);
    auto get = reinterpret_cast<Activate>(GetProcAddress(module, "DllGetActivationFactory"));
    if (!get)
        throw winrt::hresult_class_not_available();
    winrt::Windows::Foundation::IActivationFactory f{nullptr};
    winrt::check_hresult(get(winrt::get_abi(name), winrt::put_abi(f)));
    return f;
}

struct Recognizer {
    vision::TextRecognizer engine;
    vision::IImageBufferStatics buffers;
    vision::TextRecognizerOptions options;

    explicit Recognizer(HMODULE module)
        : engine(factory(module, L"SnippingTool.Vision.TextRecognizer")
                     .as<vision::ITextRecognizerStatics>().CreateAsync().get()),
          buffers(factory(module, L"SnippingTool.Vision.ImageBuffer").as<vision::IImageBufferStatics>()),
          options(factory(module, L"SnippingTool.Vision.TextRecognizerOptions")
                      .ActivateInstance<vision::TextRecognizerOptions>()) {
        options.MaxAnalysisSize({4096, 4096});
    }

    bool recognize(Exchange& data) {
        auto bitmap = ocrBitmap({data.bytes, data.bytes + data.size}, 4096);
        const auto result = engine.RecognizeTextFromImage(buffers.CreateForSoftwareBitmap(bitmap), options);
        data.width = bitmap.PixelWidth();
        data.height = bitmap.PixelHeight();
        data.count = data.length = 0;
        for (const auto& line : result.Lines()) {
            auto value = line.Text();
            const std::wstring_view text(value);
            if (text.empty())
                continue;
            if (data.length + 1 + text.size() > std::size(data.text))
                return false;
            if (data.length)
                data.text[data.length++] = L'\n';
            const auto start = data.length;
            std::copy(text.begin(), text.end(), data.text + start);
            data.length += uint32_t(text.size());
            // Keep punctuation and spaces from the recognized line. Word
            // polygons are already in image coordinates, including rotation.
            size_t offset = 0;
            for (const auto& word : line.Words()) {
                auto token = word.Text();
                if (token.empty())
                    continue;
                auto at = text.find(std::wstring_view(token), offset);
                if (at == text.npos || data.count >= std::size(data.boxes))
                    return false;
                offset = at + token.size();
                auto box = word.BoundingBox();
                auto a = box.TopLeft, b = box.TopRight, c = box.BottomLeft;
                double angle = std::atan2(b.Y-a.Y, b.X-a.X) * 180. / std::numbers::pi;
                auto width = std::hypot(b.X-a.X, b.Y-a.Y);
                auto height = std::hypot(c.X-a.X, c.Y-a.Y);
                if (!std::isfinite(angle) || !(a.X >= -1 && a.X <= data.width) ||
                    !(a.Y >= -1 && a.Y <= data.height) || !(width > 0 && width <= 8192) ||
                    !(height > 0 && height <= 8192))
                    return false;
                auto px = [](float x) { return uint32_t(std::max(0.f, std::round(x))); };
                data.boxes[data.count++] = {start + uint32_t(at), token.size(), px(a.X), px(a.Y),
                    std::max(1u, px(width)), std::max(1u, px(height)),
                    uint32_t(std::round((angle+360.)*1000)) % 360000};
            }
        }
        return data.length == 0 || data.count != 0;
    }
};

// A worker is shared across reader windows. Keep its model warm while the
// workspace is open and release the private component copies after exit.
struct VisionProcess {
    WorkerHandle process, job, section, request, finished;
    Mapping mapping;
    std::unique_ptr<PreviewProfile> profile;

    bool start() {
        profile = PreviewProfile::create(scratchRoot().wstring());
        if (!profile)
            return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        section.value = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0,
                                           sizeof(Exchange), nullptr);
        request.value = CreateEventW(&sa, FALSE, FALSE, nullptr);
        finished.value = CreateEventW(&sa, FALSE, FALSE, nullptr);
        if (!request.value || !finished.value || !section.value || !mapping.map(section.value) ||
            FAILED(CLSIDFromString(Path(profile->path()).filename().c_str(), &mapping.data->directory)))
            return false;
        job.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation,
                                                     &limits, sizeof(limits)))
            return false;
        std::wstring path(32768, L'\0');
        auto size = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
        if (!size || size >= path.size())
            return false;
        path.resize(size);
        WorkerHandle primary;
        if (launch_suspended_worker(path, L"\"" + path + L"\" --picture-worker", section.value,
                                    request.value, finished.value, process, primary))
            return false;
        if (!AssignProcessToJobObject(job.value, process.value) ||
            ResumeThread(primary.value) == DWORD(-1)) {
            TerminateProcess(process.value, 1);
            return false;
        }
        return true;
    }

    ~VisionProcess() {
        job.close();
        if (process.value)
            WaitForSingleObject(process.value, 2000);
        if (profile)
            profile->cleanup();
    }

    OcrResult recognize(const std::vector<uint8_t>& bytes, HANDLE stopping) {
        auto& data = *mapping.data;
        if (bytes.empty() || bytes.size() > sizeof(data.bytes))
            return {};
        data.size = uint32_t(bytes.size());
        data.success = false;
        std::copy(bytes.begin(), bytes.end(), data.bytes);
        HANDLE wait[] = {finished.value, process.value, stopping};
        if (!SetEvent(request.value) || WaitForMultipleObjects(3, wait, FALSE, 12000) != WAIT_OBJECT_0)
            throw winrt::hresult_error(E_FAIL);
        SecureZeroMemory(data.bytes, bytes.size());
        OcrResult out;
        if (data.success && data.count <= std::size(data.boxes) &&
            data.length <= std::size(data.text) && data.width && data.height) {
            out.text.assign(data.text, data.length);
            out.boxes.assign(data.boxes, data.boxes + data.count);
            out.width = data.width;
            out.height = data.height;
            out.oneOcr = true;
            out.status = "ok";
        }
        SecureZeroMemory(data.text, sizeof(data.text));
        SecureZeroMemory(data.boxes, sizeof(data.boxes));
        return out;
    }
};

struct Client {
    std::mutex mutex;
    std::unique_ptr<VisionProcess> worker;
    WorkerHandle stopping;
    bool unavailable = false;

    Client() {
        stopping.value = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        unavailable = !stopping.value;
    }

    bool stopped() const {
        return stopping.value && WaitForSingleObject(stopping.value, 0) == WAIT_OBJECT_0;
    }

    OcrResult read(const std::vector<uint8_t>& bytes) noexcept {
        std::unique_lock lock(mutex);
        if (stopped())
            return {};
        if (!unavailable) {
            try {
                if (!worker) {
                    worker = std::make_unique<VisionProcess>();
                    if (!worker->start())
                        throw winrt::hresult_error(E_FAIL);
                }
                auto result = worker->recognize(bytes, stopping.value);
                if (result.oneOcr && !result.text.empty())
                    return result;
            } catch (...) {
                worker.reset();
                unavailable = true;
            }
        }
        lock.unlock();
        if (stopped())
            return {};
        return recognizePicture(bytes);
    }
};
// Only the UI thread accesses this weak reference.
std::weak_ptr<Client> current;
} // namespace

PictureRecognizer previewRecognizer() {
    auto client = current.lock();
    if (!client)
        current = client = std::make_shared<Client>();
    return [client](const auto& bytes) { return client->read(bytes); };
}

void stopPreviewRecognizer() {
    // A detached recognition request can outlive its reader. Wake it before
    // taking the lock so shutdown never waits for the recognition timeout.
    if (auto client = current.lock()) {
        if (client->stopping.value)
            SetEvent(client->stopping.value);
        std::lock_guard lock(client->mutex);
        client->worker.reset();
    }
    current.reset();
}

int runVisionWorker() noexcept try {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    Mapping mapping;
    auto request = GetStdHandle(STD_OUTPUT_HANDLE), done = GetStdHandle(STD_ERROR_HANDLE);
    if (!mapping.map(GetStdHandle(STD_INPUT_HANDLE)) ||
        WaitForSingleObject(request, 10000) != WAIT_OBJECT_0)
        return 2;
    winrt::init_apartment();
    auto& data = *mapping.data;
    Recognizer reader(loadVision(data.directory));
    do {
        if (!data.size || data.size > sizeof(data.bytes))
            return 2;
        try {
            data.success = reader.recognize(data);
        } catch (...) {
            data.success = false;
        }
        if (!SetEvent(done))
            return 3;
    } while (WaitForSingleObject(request, INFINITE) == WAIT_OBJECT_0);
    return 0;
} catch (...) {
    return 1;
}
} // namespace openmailstudio::gui::ws
