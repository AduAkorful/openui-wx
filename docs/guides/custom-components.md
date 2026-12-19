# Custom native components

A host can extend the component library with its own wxWidgets controls. Generated source calls them by name like any built-in component, and the renderer creates, updates and reconciles them with the rest of the tree.

## Define a component

A component has a name, an ordered list of positional properties, a factory and an update callback:

```cpp
using namespace openui::wx;

NativeComponentRegistry components() {
    return {
        {"WxHumidityGauge",
         {{"label", NativePropertyType::string},
          {"percent", NativePropertyType::number, /*required=*/false}},
         [](wxWindow* parent) -> wxWindow* { return new HumidityGauge(parent); },
         [](wxWindow& window, std::span<const NativeValue> values) {
             auto& gauge = dynamic_cast<HumidityGauge&>(window);
             gauge.set_label(wxString::FromUTF8(std::get<std::string>(values[0])));
             gauge.set_percent(std::get_if<double>(&values[1]));   // null when omitted
         }},
    };
}

renderer_ = new RendererPanel(this, options, InspectionMode::disabled, components());
```

Generated source then uses it positionally:

```
gauge = WxHumidityGauge("North humidity", 63)
```

## Properties

Properties are `string`, `number` (a finite double) or `boolean`. Required properties must resolve before the control is created; until then the renderer waits, which matters while source is still streaming. An omitted optional property arrives as `std::monostate`.

A registry can hold up to 32 components with up to 16 properties each. Names must not clash with the standard library or with each other.

## Lifecycle

- **Create.** The factory runs on the GUI thread when the component first appears. It must return a new child of the supplied parent. The parent owns it; do not delete it yourself.
- **Update.** The update callback runs right after creation and again whenever a resolved value changes. The values are borrowed for the duration of the call.
- **Reuse.** As long as the component keeps its identity in the tree, the same native control is reused across chunks and edits.
- **Removal.** When the component leaves the tree, the renderer destroys the control after the current event returns.

## Failure handling

If the factory returns null or throws, the renderer shows a fallback and records a `native-component-failed` diagnostic. If the update callback throws, the control is disabled and the same diagnostic is recorded. Other components are unaffected.

## Rules for callbacks

These callbacks are trusted host code running inside the renderer's update:

- Keep them synchronous and fast.
- Do not call back into the `RendererPanel` from them.
- Keep the returned control alive; let wxWidgets destroy it.

Custom components display values. They cannot write runtime state or raise actions in this release. Replay sessions do not register custom components, so the factory is never called during replay.

## Accessibility

On Linux, give custom controls an accessible name so screen readers can identify them. The wxPython binding exposes `set_accessible_name`; C++ hosts can use the GTK accessible object of the widget directly. See [Accessibility](../accessibility.md).

## Example

`examples/data-inspector/` registers two controls, a summary label and a humidity gauge with an optional value, and drives them from a query.

## In Python

The wxPython binding offers the same contract with `NativeComponent` and `NativeProperty`. See [Python: custom components](python.md#custom-components).
