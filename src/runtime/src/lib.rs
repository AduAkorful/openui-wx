#![deny(unsafe_op_in_unsafe_fn)]

use std::collections::{HashMap, HashSet};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{slice, str, sync::Arc};

use openui_lang::parse::parse;
use openui_lang::runtime::{Effect, Runtime};
use openui_lang::{Element, Library, Stream, Value};
use openui_lang::value::{Plan, Step};

const SCHEMA: &str = include_str!("../../../schemas/standard.json");
const NO_PARENT: usize = usize::MAX;
const MAX_NODES: usize = 1024;

const STACK: u32 = 1;
const ROW: u32 = 2;
const LABEL: u32 = 3;
const INPUT: u32 = 4;
const BUTTON: u32 = 5;

#[repr(C)]
#[derive(Default)]
pub struct Text {
    data: *const u8,
    size: usize,
}

impl Text {
    fn from(value: &str) -> Self {
        Self { data: value.as_ptr(), size: value.len() }
    }

    // Internal callers pass initialized memory valid through the current FFI call.
    unsafe fn read(&self) -> Result<&str, ()> {
        if self.size == 0 {
            return Ok("");
        }
        if self.data.is_null() {
            return Err(());
        }
        str::from_utf8(unsafe { slice::from_raw_parts(self.data, self.size) }).map_err(|_| ())
    }
}

#[repr(C)]
#[derive(Default)]
pub struct NodeView {
    parent: usize,
    kind: u32,
    key: Text,
    statement: Text,
    text: Text,
    hint: Text,
    bold: u32,
}

#[repr(C)]
#[derive(Default)]
pub struct DiagnosticView {
    code: Text,
    statement: Text,
}

#[repr(C)]
#[derive(Default)]
pub struct EventView {
    message: Text,
    context_json: Text,
    form_json: Text,
    form_name: Text,
}

enum Interaction {
    None,
    Field {
        form: Option<String>,
        name: String,
        binding: Option<String>,
    },
    Button {
        form: Option<String>,
        plan: Option<Plan>,
        unsupported: bool,
    },
}

struct Node {
    parent: usize,
    kind: u32,
    key: String,
    statement: String,
    text: String,
    hint: String,
    bold: bool,
    interaction: Interaction,
}

impl Node {
    fn view(&self) -> NodeView {
        NodeView {
            parent: self.parent,
            kind: self.kind,
            key: Text::from(&self.key),
            statement: Text::from(&self.statement),
            text: Text::from(&self.text),
            hint: Text::from(&self.hint),
            bold: self.bold.into(),
        }
    }
}

#[derive(Default)]
struct Snapshot {
    nodes: Vec<Node>,
    diagnostics: Vec<(&'static str, String)>,
    blocked_forms: HashSet<Option<String>>,
}

struct HostEvent {
    message: String,
    context_json: String,
    form_json: String,
    form_name: String,
}

pub struct Session {
    stream: Stream,
    runtime: Runtime,
    snapshot: Snapshot,
    events: Vec<HostEvent>,
}

impl Session {
    fn new() -> Result<Self, ()> {
        let library = Arc::new(Library::from_text(SCHEMA).map_err(|_| ())?);
        Ok(Self {
            stream: Stream::new(),
            runtime: Runtime::new(library),
            snapshot: Snapshot::default(),
            events: Vec::new(),
        })
    }

    fn ingest(&mut self, source: &str, mode: u32) -> Result<(), ()> {
        let (parsed, streaming) = match mode {
            0 => (self.stream.push(source, false, self.runtime.library()), true),
            1 => (self.stream.push(source, true, self.runtime.library()), false),
            2 => (parse(source, self.runtime.library()), false),
            _ => return Err(()),
        };
        let effects = self.runtime.set_program(parsed, streaming);
        self.refresh(effects)
    }

    fn input(&mut self, index: usize, value: &str) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        let Interaction::Field { form, name, binding, .. } = &node.interaction else {
            return Err(());
        };
        let new_value = Value::Str(value.to_owned());
        let effects = match binding {
            Some(binding) => self.runtime.write(binding, new_value),
            None => self.runtime.set_field(form.as_deref(), "Input", name, new_value),
        };
        self.refresh(effects)
    }

    fn click(&mut self, index: usize) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        let Interaction::Button { form, plan, unsupported } = &node.interaction else {
            return Err(());
        };
        let unsupported_step = plan.as_ref().is_some_and(|plan| {
            plan.steps.iter().any(|step| {
                !matches!(step, Step::ToAssistant { .. } | Step::Set { .. } | Step::Reset { .. })
            })
        });
        let needs_validation = self.snapshot.blocked_forms.contains(form);
        let rejection = if *unsupported || unsupported_step {
            Some("unsupported-action")
        } else if needs_validation {
            Some("unsupported-form-validation")
        } else {
            None
        };
        if let Some(code) = rejection {
            let statement = node.statement.clone();
            self.refresh(Vec::new())?;
            self.snapshot.diagnostics.push((code, statement));
            return Ok(());
        }
        let effects = self.runtime.act(&node.text, form.as_deref(), plan.as_ref());
        self.refresh(effects)
    }

    fn refresh(&mut self, effects: Vec<Effect>) -> Result<(), ()> {
        let (root, problems) = self.runtime.tree();
        let mut snapshot = Snapshot::default();
        let parsed = self.runtime.parsed();
        for problem in parsed.errors.iter().chain(&problems) {
            snapshot.diagnostics.push((problem.code, problem.statement_id.clone().unwrap_or_default()));
        }
        if !parsed.queries.is_empty() || !parsed.mutations.is_empty() {
            snapshot.diagnostics.push(("unsupported-tool-provider", String::new()));
        }
        if let Some(root) = root.as_ref() {
            snapshot.push(root, NO_PARENT, "root", "root", None, &self.runtime)?;
        }

        self.events.clear();
        for effect in effects {
            if let Effect::Event(event) = effect {
                if event.kind == "continue_conversation" {
                    self.events.push(HostEvent {
                        message: event.message,
                        context_json: event.params.get("context").map(|v| v.to_json().to_string()).unwrap_or_default(),
                        form_json: event.form_state.to_json().to_string(),
                        form_name: event.form_name.unwrap_or_default(),
                    });
                }
            }
        }
        self.snapshot = snapshot;
        Ok(())
    }
}

fn prop<'a>(element: &'a Element, key: &str) -> &'a str {
    element.props.get(key).and_then(Value::as_str).unwrap_or("")
}

impl Snapshot {
    fn push(
        &mut self,
        element: &Element,
        parent: usize,
        slot: &str,
        occurrence: &str,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        if self.nodes.len() == MAX_NODES {
            return Err(());
        }
        let index = self.nodes.len();
        let parent_key = self.nodes.get(parent).map_or("", |node| node.key.as_str());
        let mut node = Node {
            parent,
            kind: LABEL,
            key: format!("{parent_key}/{slot}:{}:{occurrence}", element.name),
            statement: element.statement.clone().unwrap_or_default(),
            text: String::new(),
            hint: String::new(),
            bold: false,
            interaction: Interaction::None,
        };

        let layout = |default_row| match prop(element, "direction") {
            "row" => ROW,
            "column" => STACK,
            _ if default_row => ROW,
            _ => STACK,
        };
        let mut slots: &[&str] = &[];
        let mut form_name = form;
        match element.name.as_str() {
            "Stack" | "Card" => {
                node.kind = layout(false);
                slots = &["children"];
            }
            "Buttons" => {
                node.kind = layout(true);
                slots = &["buttons"];
            }
            "Form" => {
                node.kind = STACK;
                form_name = Some(prop(element, "name"));
                slots = &["fields", "buttons"];
            }
            "FormControl" => {
                node.kind = STACK;
                node.text = prop(element, "label").to_owned();
                slots = &["input"];
            }
            "CardHeader" => {
                node.text = prop(element, "title").to_owned();
                let subtitle = prop(element, "subtitle");
                if !subtitle.is_empty() {
                    if !node.text.is_empty() { node.text.push('\n'); }
                    node.text.push_str(subtitle);
                }
                node.bold = true;
            }
            "TextContent" => {
                node.text = prop(element, "text").to_owned();
                node.bold = matches!(prop(element, "size"), "small-heavy" | "large-heavy");
            }
            "Input" if matches!(prop(element, "type"), "" | "text") => {
                let name = prop(element, "name");
                let binding = match element.props.get("value") {
                    Some(Value::Bind(binding)) => Some(binding.clone()),
                    _ => None,
                };
                let value = match binding.as_deref() {
                    Some(binding) => runtime.store().get(binding).cloned().unwrap_or(Value::Null),
                    None => runtime.field(form, name),
                };
                node.kind = INPUT;
                node.key.push_str(":editable");
                node.text = value.as_str().unwrap_or("").to_owned();
                node.hint = prop(element, "placeholder").to_owned();
                let needs_validation = element.props.get("rules").is_some_and(|value| !value.is_null());
                node.interaction = Interaction::Field {
                    form: form.map(str::to_owned), name: name.to_owned(), binding,
                };
                if needs_validation {
                    self.blocked_forms.insert(form.map(str::to_owned));
                    self.diagnostics.push(("unsupported-input-rules", node.statement.clone()));
                }
            }
            "Button" => {
                node.kind = BUTTON;
                node.text = prop(element, "label").to_owned();
                let (plan, unsupported) = match element.props.get("action") {
                    Some(Value::Plan(plan)) => (Some(plan.clone()), false),
                    None | Some(Value::Null) => (None, false),
                    Some(_) => (None, true),
                };
                node.interaction = Interaction::Button {
                    form: form.map(str::to_owned), plan, unsupported,
                };
            }
            _ => {
                node.text = format!("Unsupported component: {}", element.name);
                self.diagnostics.push(("unsupported-component", node.statement.clone()));
                if slot == "input" || element.name == "Input" {
                    self.blocked_forms.insert(form.map(str::to_owned));
                }
            }
        }
        self.nodes.push(node);
        for &slot in slots {
            match element.props.get(slot) {
                Some(Value::Element(child)) => {
                    let occurrence = child.statement.as_deref().unwrap_or("inline");
                    self.push(child, index, slot, occurrence, form_name, runtime)?;
                }
                Some(Value::List(children)) => {
                    let mut counts = HashMap::new();
                    for (position, child) in children.iter().enumerate() {
                        let Value::Element(child) = child else { continue };
                        let occurrence = if let Some(statement) = child.statement.as_deref() {
                            let count = counts.entry(statement).or_insert(0);
                            let occurrence = format!("named:{statement}:{count}");
                            *count += 1;
                            occurrence
                        } else {
                            format!("inline:{position}")
                        };
                        self.push(child, index, slot, &occurrence, form_name, runtime)?;
                    }
                }
                _ => {}
            }
        }
        Ok(())
    }
}

// Handles and borrowed views are private to the C++ adapter and used on one thread.
// Its owner drops a handle following a failed mutation, where state may be partial.
fn guarded<T: Default>(f: impl FnOnce() -> Result<T, ()>) -> T {
    catch_unwind(AssertUnwindSafe(f)).ok().and_then(Result::ok).unwrap_or_default()
}

#[unsafe(no_mangle)]
pub extern "C" fn ouwx_runtime_new() -> *mut Session {
    guarded(|| Ok(Box::into_raw(Box::new(Session::new()?))))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_drop(session: *mut Session) {
    guarded(|| {
        if !session.is_null() {
            drop(unsafe { Box::from_raw(session) });
        }
        Ok(())
    });
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_ingest(session: *mut Session, text: Text, mode: u32) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }.ok_or(())?.ingest(unsafe { text.read() }?, mode)?;
        Ok(true)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_input(session: *mut Session, index: usize, value: Text) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }.ok_or(())?.input(index, unsafe { value.read() }?)?;
        Ok(true)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_click(session: *mut Session, index: usize) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }.ok_or(())?.click(index)?;
        Ok(true)
    })
}

#[repr(C)]
#[derive(Default)]
pub struct Counts {
    nodes: usize,
    diagnostics: usize,
    events: usize,
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_counts(session: *const Session) -> Counts {
    guarded(|| {
        let session = unsafe { session.as_ref() }.ok_or(())?;
        Ok(Counts {
            nodes: session.snapshot.nodes.len(),
            diagnostics: session.snapshot.diagnostics.len(),
            events: session.events.len(),
        })
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_node(session: *const Session, index: usize) -> NodeView {
    guarded(|| Ok(unsafe { session.as_ref() }.ok_or(())?.snapshot.nodes.get(index).ok_or(())?.view()))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_diagnostic(session: *const Session, index: usize) -> DiagnosticView {
    guarded(|| {
        let (code, statement) = unsafe { session.as_ref() }.ok_or(())?.snapshot.diagnostics.get(index).ok_or(())?;
        Ok(DiagnosticView { code: Text::from(code), statement: Text::from(statement) })
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_event(session: *const Session, index: usize) -> EventView {
    guarded(|| {
        let value = unsafe { session.as_ref() }.ok_or(())?.events.get(index).ok_or(())?;
        Ok(EventView {
            message: Text::from(&value.message),
            context_json: Text::from(&value.context_json),
            form_json: Text::from(&value.form_json),
            form_name: Text::from(&value.form_name),
        })
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn named_occurrences_keep_distinct_keys_when_a_reference_resolves() {
        let mut session = Session::new().unwrap();
        session.ingest("root = Stack([late, label, label])\nlabel = TextContent(\"One\")\n", 0).unwrap();
        let keys: Vec<_> = session.snapshot.nodes.iter()
            .filter(|node| node.statement == "label")
            .map(|node| node.key.clone())
            .collect();
        assert_eq!(keys.len(), 2);
        assert_ne!(keys[0], keys[1]);

        session.ingest("late = TextContent(\"Before\")\n", 1).unwrap();
        assert_eq!(session.snapshot.nodes[1].statement, "late");
        assert_eq!(session.snapshot.nodes[2].key, keys[0]);
        assert_eq!(session.snapshot.nodes[3].key, keys[1]);
    }

    #[test]
    fn action_with_an_unsupported_step_does_not_make_partial_state_changes() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "$value = \"original\"\n",
            "root = Stack([button])\n",
            "button = Button(\"Open\", Action([@Set($value, \"changed\"), @OpenUrl(\"https://example.com\")]))\n",
        ), 2).unwrap();

        for _ in 0..2 {
            session.click(1).unwrap();
            assert!(session.events.is_empty());
            assert_eq!(session.runtime.store().get("$value"), Some(&Value::Str("original".into())));
            assert_eq!(session.snapshot.diagnostics.iter()
                .filter(|(code, _)| *code == "unsupported-action").count(), 1);
        }
    }

    #[test]
    fn unsupported_form_rules_prevent_submission() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "root = Stack([field, actions])\n",
            "field = Input(\"name\", \"Name\", \"text\", {required: true})\n",
            "actions = Buttons([Button(\"Send\")])\n",
        ), 2).unwrap();
        let button = session.snapshot.nodes.iter().position(|node| node.kind == BUTTON).unwrap();
        session.click(button).unwrap();
        assert!(session.events.is_empty());
        assert!(session.snapshot.diagnostics.iter().any(|(code, _)| *code == "unsupported-form-validation"));
    }

    #[test]
    fn an_unsupported_field_also_prevents_submission() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "root = Stack([field, actions])\n",
            "field = Input(\"email\", \"Email\", \"email\", {required: true})\n",
            "actions = Buttons([Button(\"Send\")])\n",
        ), 2).unwrap();
        let button = session.snapshot.nodes.iter().position(|node| node.kind == BUTTON).unwrap();
        session.click(button).unwrap();
        assert!(session.events.is_empty());
        assert!(session.snapshot.diagnostics.iter().any(|(code, _)| *code == "unsupported-form-validation"));
    }
}
