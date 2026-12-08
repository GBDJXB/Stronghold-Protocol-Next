# Third-party sources and dependencies
English | [简体中文](third-party.md)

## Current capture implementation: Windows WGC and the Microsoft sample

The current program directly uses the Windows Graphics Capture, D3D11, DWM, and WIC system interfaces and uses the C++/WinRT headers in the installed Windows SDK.

The WGC/Win32 HWND integration references [Microsoft Windows.UI.Composition-Win32-Samples / ScreenCaptureforHWND](https://github.com/microsoft/Windows.UI.Composition-Win32-Samples/tree/master/cpp/ScreenCaptureforHWND). The Microsoft sample uses the MIT License, and a license copy is retained at [Microsoft-Win32-Capture-LICENSE.txt](../third_party/Microsoft-Win32-Capture-LICENSE.txt). The project's isolated worker process, client-area validation, timestamp passing, and archiving are encapsulated within the project; the sample's UI and window-operation flow are not incorporated. Use of the system SDK remains subject to its corresponding terms.

## Reference implementation boundaries

[MAA capture research](research-maa-pc-capture.md) and the other `research-*.md` documents preserve historical option assessments and upstream source links. They do not represent dependencies of the current build or distribution.

The local Stronghold-Protocol-Auto project is used as a reference for original dimensions, process timeout isolation, and source-verification experience. Next independently implements the C++ interfaces and does not incorporate its Python runtime, input control, or strategy modules.

PNG encoding and decoding use Windows WIC.

## Offline recognition: ONNX Runtime C API

The project distributes only `onnxruntime_c_api.h` and `onnxruntime_ep_c_api.h` from Microsoft ONNX Runtime v1.24.4. These files are taken from the [official v1.24.4 source](https://github.com/microsoft/onnxruntime/tree/v1.24.4/include/onnxruntime/core/session), and the MIT-licensed copy is `third_party/onnxruntime-LICENSE.txt`. No third-party runtime DLLs or models are copied.

Inference requires an explicit, trusted MAA installation directory and dynamically loads that directory's `onnxruntime_maa.dll` (locally verified as 1.29.0, which can request C API 24), along with the `resource/PaddleOCR/rec` model and dictionary. An unavailable C API version, model errors, and missing dependencies must produce explicit errors and must not be replaced with a guessed classification. MAA's task file `resource/tasks/MiniGame/SPA.json` is documented as "Stronghold Protocol: Covenant"; the task image, coordinates, and templates cannot be treated as verified rules for this project's "Stronghold Protocol – Regulations." MAA's wrapping of general-purpose OCR models and its image understanding are not equivalent to acceptance of this ticket's classification; this ticket performs neural inference on its own archived RGB images.

MAA components in the installation directory, the ONNX model, and its dictionary are each governed by their original distribution licenses. The current implementation references the user's existing installation and does not repackage the installation's resources or claim that the models are owned by this project. If models are distributed in the future, the corresponding model licenses must first be verified separately.
