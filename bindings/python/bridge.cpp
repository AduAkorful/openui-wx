#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "../../src/renderer/platform/gtk_accessibility.hpp"
#include "openui/wx/renderer_panel.hpp"

#ifndef __WXGTK__
#error The wxPython embedding proof requires wxGTK.
#endif

#include <wx/bitmap.h>
#include <wxPython/sip.h>
#include <wxPython/wxpy_api.h>

#include <dlfcn.h>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

namespace {

using openui::wx::ActionEvent;
using openui::wx::RendererPanel;
using openui::wx::SessionId;
using openui::wx::ToolKind;
using openui::wx::UpdateResult;
using PyRef = std::unique_ptr<PyObject, decltype(&Py_DecRef)>;

constexpr auto mount_capsule = "openui_wx.Mount";

// wxWidgets owns the child. Only the GUI thread reads or writes these fields.
struct Mount {
    wxWindow* window = nullptr;
    std::optional<ActionEvent> action;

    RendererPanel& renderer() const { return *static_cast<RendererPanel*>(window); }
};

using MountRef = std::shared_ptr<Mount>;
using CallbackOwner = std::shared_ptr<PyRef>;
using WeakCallbackOwner = std::weak_ptr<PyRef>;

// Only the capsule owns the Python weakref. The C++ widget registry can
// survive the Python host without holding its callbacks or creating a cycle.
struct MountHandle {
    MountRef mount;
    CallbackOwner callbacks;
};

class MountLifetime final : public wxClientData {
public:
    explicit MountLifetime(MountRef mount) : mount_(std::move(mount)) {}
    ~MountLifetime() override {
        // The child owns this guard, so invalidation cannot be intercepted by
        // a wxPython handler that consumes the window destroy event.
        mount_->window = nullptr;
        mount_->action.reset();
    }

private:
    MountRef mount_;
};

template <class Function>
PyObject* guarded(Function&& function) {
    try {
        return function();
    } catch (const std::bad_alloc&) {
        return PyErr_NoMemory();
    } catch (...) {
        PyErr_SetString(PyExc_RuntimeError, "The native OpenUI renderer raised an exception.");
        return nullptr;
    }
}

bool on_gui_thread() {
    if (wxIsMainThread() && wxTheApp) return true;
    PyErr_SetString(PyExc_RuntimeError, "An active wx.App and its GUI thread are required.");
    return false;
}

void release_mount(PyObject* capsule) {
    // The capsule may be finalized off the GUI thread. It owns no wxWindow.
    delete static_cast<MountHandle*>(PyCapsule_GetPointer(capsule, mount_capsule));
}

Mount* active_mount(PyObject* capsule) {
    if (!on_gui_thread()) return nullptr;
    const auto* handle = static_cast<MountHandle*>(PyCapsule_GetPointer(capsule, mount_capsule));
    if (!handle) return nullptr;
    auto* mount = handle->mount.get();
    if (auto* panel = dynamic_cast<RendererPanel*>(mount->window); panel && !panel->IsBeingDeleted()) return mount;
    PyErr_SetString(PyExc_RuntimeError, "The OpenUI preview has been destroyed.");
    return nullptr;
}

bool add_tools(openui::wx::RendererOptions& options, PyObject* names, ToolKind kind) {
    for (Py_ssize_t index = 0; index < PyTuple_GET_SIZE(names); ++index) {
        Py_ssize_t size;
        const char* name = PyUnicode_AsUTF8AndSize(PyTuple_GET_ITEM(names, index), &size);
        if (!name) return false;
        const std::string_view value(name, static_cast<std::size_t>(size));
        if (value.empty() || value.find('\0') != std::string_view::npos) {
            PyErr_SetString(PyExc_ValueError, "Tool names must be nonempty and contain no NUL characters.");
            return false;
        }
        options.allowed_tools.push_back({std::string(value), kind});
    }
    return true;
}

struct NativeCallbackFailed {};

[[noreturn]] void callback_failed() {
    PyErr_Clear();
    throw NativeCallbackFailed{};
}

bool python_runtime_available() {
    if (!Py_IsInitialized()) return false;
#if PY_VERSION_HEX >= 0x030D0000
    if (Py_IsFinalizing()) return false;
#else
    // CPython 3.12 provides the same check under its earlier private name.
    if (_Py_IsFinalizing()) return false;
#endif
    return true;
}

// Phoenix can recreate a dropped wrapper as the base wx class. The private
// native mount keeps the factory's exact wrapper through child destruction.
class PythonWidget final : public wxClientData {
public:
    explicit PythonWidget(PyRef widget) : widget_(std::move(widget)) {}
    ~PythonWidget() override {
        if (!python_runtime_available()) {
            widget_.release();
            return;
        }
        wxPyThreadBlocker gil;
        widget_.reset();
    }

    PyObject* get() const { return widget_.get(); }

private:
    PyRef widget_;
};

PyObject* wrap_native_value(const openui::wx::NativeValue& value) {
    if (const auto* text = std::get_if<std::string>(&value)) {
        return PyUnicode_DecodeUTF8(text->data(), static_cast<Py_ssize_t>(text->size()), "strict");
    }
    if (const auto* number = std::get_if<double>(&value)) return PyFloat_FromDouble(*number);
    if (const auto* flag = std::get_if<bool>(&value)) return PyBool_FromLong(*flag);
    return Py_NewRef(Py_None);
}

// The caller holds the GIL while using the weakref and borrowing its target.
PyRef lock_component_owner(const WeakCallbackOwner& owner) {
    const auto anchor = owner.lock();
    PyRef target(anchor ? PyObject_CallNoArgs(anchor->get()) : nullptr, Py_DecRef);
    if (!target || target.get() == Py_None) callback_failed();
    return target;
}

wxWindow* make_widget(const WeakCallbackOwner& owner, Py_ssize_t index, wxWindow* parent) {
    if (owner.expired() || !python_runtime_available()) return nullptr;
    wxPyThreadBlocker gil;
    auto target = lock_component_owner(owner);
    PyRef wrapper(wxPyConstructObject(parent, "wxPanel", false), Py_DecRef);
    if (!wrapper) callback_failed();
    PyRef child(PyObject_CallMethod(target.get(), "_create_native_widget", "nO", index, wrapper.get()), Py_DecRef);
    if (!child) callback_failed();
    void* pointer = nullptr;
    if (!wxPyConvertWrappedPtr(child.get(), &pointer, "wxWindow") || !pointer) callback_failed();
    auto* window = static_cast<wxWindow*>(pointer);
    if (window->IsTopLevel() || window->IsBeingDeleted() || window->GetParent() != parent
        || parent->GetChildren().GetCount() != 1)
        callback_failed();
    parent->SetClientObject(new PythonWidget(std::move(child)));
    return window;
}

void update_widget(const WeakCallbackOwner& owner, Py_ssize_t index, wxWindow& child,
                   std::span<const openui::wx::NativeValue> values) {
    if (owner.expired() || !python_runtime_available()) throw NativeCallbackFailed{};
    wxPyThreadBlocker gil;
    auto target = lock_component_owner(owner);
    auto* widget = dynamic_cast<PythonWidget*>(child.GetParent()->GetClientObject());
    if (!widget) callback_failed();
    PyRef control(Py_NewRef(widget->get()), Py_DecRef);
    PyRef props(PyTuple_New(static_cast<Py_ssize_t>(values.size())), Py_DecRef);
    if (!props) callback_failed();
    for (std::size_t i = 0; i < values.size(); ++i) {
        auto* value = wrap_native_value(values[i]);
        if (!value) callback_failed();
        PyTuple_SET_ITEM(props.get(), static_cast<Py_ssize_t>(i), value);
    }
    PyRef result(PyObject_CallMethod(target.get(), "_update_native_widget", "nOO", index, control.get(), props.get()),
                 Py_DecRef);
    if (!result) callback_failed();
}

bool add_components(openui::wx::NativeComponentRegistry& registry, PyObject* schemas, const WeakCallbackOwner& owner) {
    for (Py_ssize_t index = 0; index < PyTuple_GET_SIZE(schemas); ++index) {
        const char* name;
        Py_ssize_t name_size;
        PyObject* properties;
        if (!PyArg_ParseTuple(PyTuple_GET_ITEM(schemas, index), "s#O!", &name, &name_size, &PyTuple_Type, &properties))
            return false;

        openui::wx::NativeComponent entry;
        entry.name.assign(name, static_cast<std::size_t>(name_size));
        for (Py_ssize_t prop = 0; prop < PyTuple_GET_SIZE(properties); ++prop) {
            const char* key;
            Py_ssize_t size;
            int kind;
            PyObject* required;
            if (!PyArg_ParseTuple(PyTuple_GET_ITEM(properties, prop), "s#iO!", &key, &size, &kind, &PyBool_Type,
                                  &required))
                return false;
            using Type = openui::wx::NativePropertyType;
            if (kind < static_cast<int>(Type::string) || kind > static_cast<int>(Type::boolean)) {
                PyErr_SetString(PyExc_ValueError, "Unknown native property type.");
                return false;
            }
            entry.properties.push_back(
                {std::string(key, static_cast<std::size_t>(size)), static_cast<Type>(kind), required == Py_True});
        }
        entry.create = [owner, index](wxWindow* parent) { return make_widget(owner, index, parent); };
        entry.update = [owner, index](wxWindow& child, std::span<const openui::wx::NativeValue> values) {
            update_widget(owner, index, child, values);
        };
        registry.push_back(std::move(entry));
    }
    return true;
}

PyObject* attach(PyObject*, PyObject* args) {
    if (!on_gui_thread()) return nullptr;
    PyObject* parent_object;
    PyObject* queries;
    PyObject* mutations;
    PyObject* schemas;
    if (!PyArg_ParseTuple(args, "OO!O!O!", &parent_object, &PyTuple_Type, &queries, &PyTuple_Type, &mutations,
                          &PyTuple_Type, &schemas))
        return nullptr;
    return guarded([&]() -> PyObject* {
        void* pointer = nullptr;
        if (!wxPyConvertWrappedPtr(parent_object, &pointer, "wxPanel") || !pointer) {
            if (!PyErr_Occurred()) PyErr_SetString(PyExc_TypeError, "Expected a live wx.Panel.");
            return nullptr;
        }
        auto& parent = *static_cast<wxPanel*>(pointer);
        if (parent.IsBeingDeleted() || parent.GetSizer() || !parent.GetChildren().empty()) {
            PyErr_SetString(PyExc_ValueError, "The OpenUI preview requires an empty wx.Panel.");
            return nullptr;
        }

        openui::wx::RendererOptions options;
        if (!add_tools(options, queries, ToolKind::query) || !add_tools(options, mutations, ToolKind::mutation))
            return nullptr;

        auto mount = std::make_shared<Mount>();
        auto handle = std::make_unique<MountHandle>(MountHandle{mount, {}});
        openui::wx::NativeComponentRegistry registry;
        if (PyTuple_GET_SIZE(schemas)) {
            PyRef owner(PyWeakref_NewRef(parent_object, nullptr), Py_DecRef);
            if (!owner) return nullptr;
            handle->callbacks = std::make_shared<PyRef>(std::move(owner));
            if (!add_components(registry, schemas, handle->callbacks)) return nullptr;
        }
        PyRef capsule(PyCapsule_New(handle.get(), mount_capsule, release_mount), Py_DecRef);
        if (!capsule) return nullptr;
        handle.release();

        auto sizer = std::make_unique<wxBoxSizer>(wxVERTICAL);
        auto panel = std::make_unique<RendererPanel>(&parent, std::move(options), openui::wx::InspectionMode::enabled,
                                                     std::move(registry));
        panel->SetClientObject(new MountLifetime(mount));
        mount->window = panel.get();
        panel->set_action_handler([mount](const ActionEvent& action) { mount->action = action; });
        sizer->Add(panel.get(), 1, wxEXPAND);
        parent.SetSizer(sizer.release());
        panel.release();
        parent.Layout();
        return capsule.release();
    });
}

PyObject* register_image(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* source;
    PyObject* bitmap;
    if (!PyArg_ParseTuple(args, "OOO", &capsule, &source, &bitmap)) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    Py_ssize_t size;
    const char* name = PyUnicode_AsUTF8AndSize(source, &size);
    if (!name) return nullptr;
    return guarded([&]() -> PyObject* {
        void* pointer = nullptr;
        if (!wxPyConvertWrappedPtr(bitmap, &pointer, "wxBitmap") || !pointer) {
            if (!PyErr_Occurred()) PyErr_SetString(PyExc_TypeError, "Expected a live wx.Bitmap.");
            return nullptr;
        }
        return PyBool_FromLong(mount->renderer().register_image(std::string_view(name, static_cast<std::size_t>(size)),
                                                                *static_cast<wxBitmap*>(pointer)));
    });
}

PyObject* begin(PyObject*, PyObject* capsule) {
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    return guarded([&]() -> PyObject* {
        const auto session = mount->renderer().begin_stream();
        if (!session) {
            PyErr_SetString(PyExc_RuntimeError, "Could not start an OpenUI stream.");
            return nullptr;
        }
        mount->action.reset();
        return PyLong_FromUnsignedLongLong(session);
    });
}

PyObject* append(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* token;
    const char* bytes;
    Py_ssize_t size;
    if (!PyArg_ParseTuple(args, "OOy#", &capsule, &token, &bytes, &size)) return nullptr;
    const auto session = PyLong_AsUnsignedLongLong(token);
    if (PyErr_Occurred()) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    return guarded([&] {
        const auto result = mount->renderer().append_chunk(session, {bytes, static_cast<std::size_t>(size)});
        return PyLong_FromLong(static_cast<long>(result));
    });
}

template <UpdateResult (RendererPanel::*operation)(SessionId)>
PyObject* end_stream(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* token;
    if (!PyArg_ParseTuple(args, "OO", &capsule, &token)) return nullptr;
    const auto session = PyLong_AsUnsignedLongLong(token);
    if (PyErr_Occurred()) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    return guarded([&] { return PyLong_FromLong(static_cast<long>((mount->renderer().*operation)(session))); });
}

PyObject* alive(PyObject*, PyObject* capsule) {
    if (!on_gui_thread()) return nullptr;
    const auto* handle = static_cast<MountHandle*>(PyCapsule_GetPointer(capsule, mount_capsule));
    if (!handle) return nullptr;
    const auto* panel = dynamic_cast<RendererPanel*>(handle->mount->window);
    return PyBool_FromLong(panel && !panel->IsBeingDeleted());
}

PyObject* poll_tools(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* token;
    if (!PyArg_ParseTuple(args, "OO", &capsule, &token)) return nullptr;
    const auto session = PyLong_AsUnsignedLongLong(token);
    if (PyErr_Occurred()) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    return guarded([&]() -> PyObject* {
        PyRef requests(PyList_New(0), Py_DecRef);
        if (!requests) return nullptr;
        for (const auto& request : mount->renderer().poll_tools(session)) {
            PyRef row(Py_BuildValue("(Ks#s#OO)", static_cast<unsigned long long>(request.id), request.name.data(),
                                    static_cast<Py_ssize_t>(request.name.size()), request.arguments_json.data(),
                                    static_cast<Py_ssize_t>(request.arguments_json.size()),
                                    request.kind == ToolKind::mutation ? Py_True : Py_False,
                                    request.confirmed ? Py_True : Py_False),
                      Py_DecRef);
            if (!row || PyList_Append(requests.get(), row.get()) < 0) return nullptr;
        }
        return requests.release();
    });
}

PyObject* complete_tool(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* token;
    PyObject* request;
    PyObject* payload;
    if (!PyArg_ParseTuple(args, "OOOO", &capsule, &token, &request, &payload)) return nullptr;
    const auto session = PyLong_AsUnsignedLongLong(token);
    if (PyErr_Occurred()) return nullptr;
    const auto id = PyLong_AsUnsignedLongLong(request);
    if (PyErr_Occurred()) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    const bool success = payload != Py_None;
    std::string_view result;
    if (success) {
        char* data;
        Py_ssize_t size;
        if (PyBytes_AsStringAndSize(payload, &data, &size) < 0) return nullptr;
        result = {data, static_cast<std::size_t>(size)};
    }
    return guarded([&] {
        return PyLong_FromLong(static_cast<long>(mount->renderer().complete_tool(session, id, success, result)));
    });
}

PyObject* confirm_mutation(PyObject*, PyObject* args) {
    PyObject* capsule;
    PyObject* token;
    PyObject* request;
    PyObject* approved;
    if (!PyArg_ParseTuple(args, "OOOO!", &capsule, &token, &request, &PyBool_Type, &approved)) return nullptr;
    const auto session = PyLong_AsUnsignedLongLong(token);
    if (PyErr_Occurred()) return nullptr;
    const auto id = PyLong_AsUnsignedLongLong(request);
    if (PyErr_Occurred()) return nullptr;
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    return guarded([&] {
        const auto status = mount->renderer().confirm_mutation(session, id, approved == Py_True);
        return PyLong_FromLong(static_cast<long>(status));
    });
}

PyObject* diagnostics(PyObject*, PyObject* capsule) {
    const auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    const auto& entries = mount->renderer().diagnostics();
    PyRef result(PyList_New(0), Py_DecRef);
    if (!result) return nullptr;
    for (const auto& entry : entries) {
        PyRef row(Py_BuildValue("(s#s#)", entry.code.data(), static_cast<Py_ssize_t>(entry.code.size()),
                                entry.statement.data(), static_cast<Py_ssize_t>(entry.statement.size())),
                  Py_DecRef);
        if (!row || PyList_Append(result.get(), row.get()) < 0) return nullptr;
    }
    return result.release();
}

PyObject* state_json(PyObject*, PyObject* capsule) {
    const auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    const auto* snapshot = mount->renderer().inspection();
    if (!snapshot) Py_RETURN_NONE;
    const auto& json = snapshot->state_json;
    return PyUnicode_DecodeUTF8(json.data(), static_cast<Py_ssize_t>(json.size()), "strict");
}

PyObject* take_action(PyObject*, PyObject* capsule) {
    auto* mount = active_mount(capsule);
    if (!mount) return nullptr;
    if (!mount->action) Py_RETURN_NONE;
    const auto& action = *mount->action;
    auto* result =
        Py_BuildValue("{s:K,s:s#,s:s#,s:s#,s:s#}", "session", static_cast<unsigned long long>(action.session),
                      "statement", action.statement.data(), static_cast<Py_ssize_t>(action.statement.size()), "message",
                      action.message.data(), static_cast<Py_ssize_t>(action.message.size()), "form_name",
                      action.form_name.data(), static_cast<Py_ssize_t>(action.form_name.size()), "form_json",
                      action.form_json.data(), static_cast<Py_ssize_t>(action.form_json.size()));
    if (result) mount->action.reset();
    return result;
}

struct CloseLibrary {
    void operator()(void* handle) const noexcept { dlclose(handle); }
};
using Library = std::unique_ptr<void, CloseLibrary>;

Library loaded_library(const char* filename) { return Library(dlopen(filename, RTLD_NOW | RTLD_NOLOAD)); }

Library library_containing(const void* address) {
    Dl_info info{};
    if (address && dladdr(address, &info) != 0) return loaded_library(info.dli_fname);
    return Library();
}

bool same_symbol(const Library& phoenix, const Library& bridge, const Library& renderer, const char* symbol) {
    const auto* address = dlsym(phoenix.get(), symbol);
    return address && address == dlsym(bridge.get(), symbol) && address == dlsym(renderer.get(), symbol);
}

int verify_wx_build(PyObject*) {
    PyRef wx(PyImport_ImportModule("wx"), Py_DecRef);
    if (!wx) return -1;
    PyRef version(PyObject_GetAttrString(wx.get(), "wxWidgets_version"), Py_DecRef);
    if (!version) return -1;
    // Distros update wxGTK within a stable series without rebuilding wxPython, so its
    // recorded patch release can trail the library. wxWidgets keeps the ABI within a
    // stable series; the shared-library identity check below confirms one loaded build.
    constexpr std::string_view series = "wxWidgets " wxSTRINGIZE(wxMAJOR_VERSION) "." wxSTRINGIZE(wxMINOR_VERSION) ".";
    Py_ssize_t version_size = 0;
    const char* version_text =
        PyUnicode_Check(version.get()) ? PyUnicode_AsUTF8AndSize(version.get(), &version_size) : nullptr;
    if (!version_text && PyErr_Occurred()) return -1;
    if (!version_text || !std::string_view(version_text, static_cast<std::size_t>(version_size)).starts_with(series)) {
        PyErr_SetString(PyExc_ImportError,
                        "wxPython must use a wxWidgets version from the " wxSTRINGIZE(wxMAJOR_VERSION) "." wxSTRINGIZE(
                            wxMINOR_VERSION) " series used to build OpenUI.");
        return -1;
    }
    PyRef core(PyImport_ImportModule("wx._core"), Py_DecRef);
    if (!core) return -1;
    PyRef path(PyModule_GetFilenameObject(core.get()), Py_DecRef);
    if (!path) return -1;
    const char* filename = PyUnicode_AsUTF8(path.get());
    if (!filename) return -1;
    const auto phoenix = loaded_library(filename);
    const auto bridge = library_containing(reinterpret_cast<const void*>(&verify_wx_build));
    const auto renderer =
        bridge ? library_containing(dlsym(bridge.get(), "_ZN6openui2wx13RendererPanel12begin_streamEv")) : Library();
    // Check a wxGTK core dependency symbol and the wxBase app singleton
    // against the three ELF dependency trees before converting a wx object.
    if (!phoenix || !bridge || !renderer || !same_symbol(phoenix, bridge, renderer, "_ZN12wxWindowBase9FindFocusEv")
        || !same_symbol(phoenix, bridge, renderer, "_ZN16wxAppConsoleBase14ms_appInstanceE")) {
        PyErr_SetString(PyExc_ImportError,
                        "wxPython and OpenUI must load the same shared wxGTK core and base libraries.");
        return -1;
    }
    return wxPyGetAPIPtr() ? 0 : -1;
}

PyObject* set_accessible_name(PyObject*, PyObject* args) {
    if (!on_gui_thread()) return nullptr;
    PyObject* wrapped;
    const char* name;
    Py_ssize_t size;
    if (!PyArg_ParseTuple(args, "Os#", &wrapped, &name, &size)) return nullptr;
    void* pointer = nullptr;
    if (!wxPyConvertWrappedPtr(wrapped, &pointer, "wxWindow") || !pointer) {
        if (!PyErr_Occurred()) PyErr_SetString(PyExc_TypeError, "Expected a live wx.Window.");
        return nullptr;
    }
    if (std::string_view(name, static_cast<std::size_t>(size)).find('\0') != std::string_view::npos) {
        PyErr_SetString(PyExc_ValueError, "An accessible name cannot contain a NUL character.");
        return nullptr;
    }
    return guarded([&]() -> PyObject* {
#if defined(__WXGTK3__)
        auto* window = static_cast<wxWindow*>(pointer);
        return PyBool_FromLong(
            !window->IsBeingDeleted()
            && openui::wx::detail::set_gtk_accessible_name(window->GetConnectWidget(),
                                                           wxString::FromUTF8(name, static_cast<std::size_t>(size))));
#else
        Py_RETURN_FALSE;
#endif
    });
}

PyMethodDef methods[] = {
    {"set_accessible_name", set_accessible_name, METH_VARARGS, nullptr},
    {"attach", attach, METH_VARARGS, nullptr},
    {"begin", begin, METH_O, nullptr},
    {"register_image", register_image, METH_VARARGS, nullptr},
    {"append", append, METH_VARARGS, nullptr},
    {"finish", end_stream<&RendererPanel::finish_stream>, METH_VARARGS, nullptr},
    {"cancel", end_stream<&RendererPanel::cancel_stream>, METH_VARARGS, nullptr},
    {"alive", alive, METH_O, nullptr},
    {"poll_tools", poll_tools, METH_VARARGS, nullptr},
    {"complete_tool", complete_tool, METH_VARARGS, nullptr},
    {"confirm_mutation", confirm_mutation, METH_VARARGS, nullptr},
    {"diagnostics", diagnostics, METH_O, nullptr},
    {"state_json", state_json, METH_O, nullptr},
    {"take_action", take_action, METH_O, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

PyModuleDef_Slot slots[] = {
    {Py_mod_exec, reinterpret_cast<void*>(verify_wx_build)},
    {Py_mod_multiple_interpreters, Py_MOD_MULTIPLE_INTERPRETERS_NOT_SUPPORTED},
    {0, nullptr},
};

PyModuleDef module = {
    PyModuleDef_HEAD_INIT, "_openui_wx", nullptr, 0, methods, slots, nullptr, nullptr, nullptr,
};

} // namespace

PyMODINIT_FUNC PyInit__openui_wx() { return PyModuleDef_Init(&module); }
