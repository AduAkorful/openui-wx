#![deny(unsafe_op_in_unsafe_fn)]

use std::collections::{HashMap, HashSet};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{slice, str, sync::Arc};

use openui_lang::parse::parse;
use openui_lang::rules::{self, Rule};
use openui_lang::runtime::{Effect, Event, Runtime};
use openui_lang::{Element, Library, Stream, Value};
use openui_lang::value::{Plan, Step};

mod tools;
use tools::{Origin, Tools};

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
    component: Text,
    statement: Text,
    action: Text,
    params_json: Text,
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
        rules: Vec<Rule>,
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
    origin: Origin,
    action: String,
    params_json: String,
    message: String,
    context_json: String,
    form_json: String,
    form_name: String,
}

pub struct Session {
    stream: Stream,
    source: Option<String>,
    runtime: Runtime,
    snapshot: Snapshot,
    events: Vec<HostEvent>,
    tools: Tools,
    allowed_actions: HashSet<String>,
}

#[derive(Debug, PartialEq, Eq)]
enum EditOutcome {
    Applied,
    TooLarge,
    PendingMutation,
}

impl Session {
    fn new() -> Result<Self, ()> {
        let library = Arc::new(Library::from_text(SCHEMA).map_err(|_| ())?);
        Ok(Self::with_library(library))
    }

    fn with_library(library: Arc<Library>) -> Self {
        let mut runtime = Runtime::new(library);
        runtime.min_refresh_ms = 250;
        Self {
            stream: Stream::new(),
            source: None,
            runtime,
            snapshot: Snapshot::default(),
            events: Vec::new(),
            tools: Tools::default(),
            allowed_actions: HashSet::new(),
        }
    }

    fn ingest(&mut self, source: &str, mode: u32) -> Result<(), ()> {
        let (parsed, streaming) = match mode {
            0 => (self.stream.push(source, false, self.runtime.library()), true),
            1 => {
                let parsed = self.stream.push(source, true, self.runtime.library());
                self.source = Some(self.stream.text().to_owned());
                self.stream = Stream::new();
                (parsed, false)
            }
            2 => {
                self.source = Some(source.to_owned());
                (parse(source, self.runtime.library()), false)
            }
            _ => return Err(()),
        };
        let effects = self.runtime.set_program(parsed, streaming);
        self.refresh(effects)
    }

    fn apply_edit(&mut self, patch: &str, byte_limit: usize) -> Result<EditOutcome, ()> {
        let source = self.source.as_deref().ok_or(())?;
        if self.tools.mutation_pending() {
            return Ok(EditOutcome::PendingMutation);
        }
        let merged = openui_lang::merge::merge(source, patch);
        if merged.len() > byte_limit {
            return Ok(EditOutcome::TooLarge);
        }
        let parsed = parse(&merged, self.runtime.library());
        let effects = self.runtime.set_program(parsed, false);
        self.source = Some(merged);
        self.refresh(effects)?;
        Ok(EditOutcome::Applied)
    }

    fn input(&mut self, index: usize, value: &str) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        let Interaction::Field { form, name, binding, .. } = &node.interaction else {
            return Err(());
        };
        let new_value = Value::Str(value.to_owned());
        let effects = match binding {
            Some(binding) => self.runtime.write(binding, new_value),
            None => self.runtime.set_field(form.as_deref(), "input", name, new_value),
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
                match step {
                    Step::Run { mutation, .. } => self.source.is_none()
                        || (*mutation && self.tools.mutation_pending()),
                    Step::ToAssistant { .. } | Step::Set { .. } | Step::Reset { .. } => false,
                    Step::Custom { name, .. } => !self.allowed_actions.contains(name),
                    Step::OpenUrl { url } => !self.allowed_actions.contains("open_url")
                        || !url::Url::parse(url).is_ok_and(|url| {
                            matches!(url.scheme(), "http" | "https") && url.has_host()
                                && url.username().is_empty() && url.password().is_none()
                        }),
                }
            })
        });
        let needs_validation = self.snapshot.blocked_forms.contains(form);
        let invalid_fields: Vec<_> = self.snapshot.nodes.iter().filter_map(|field| {
            let Interaction::Field { form: scope, rules, .. } = &field.interaction else { return None };
            if scope != form || rules.is_empty() {
                return None;
            }
            rules::check(&Value::Str(field.text.clone()), rules).map(|_| field.statement.clone())
        }).collect();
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
        if !invalid_fields.is_empty() {
            self.refresh(Vec::new())?;
            self.snapshot.diagnostics.extend(invalid_fields.into_iter()
                .map(|statement| ("invalid-form-field", statement)));
            return Ok(());
        }
        let origin = Origin { component: node.key.clone(), statement: node.statement.clone() };
        let effects = self.runtime.act(&node.text, form.as_deref(), plan.as_ref());
        let events = self.tools.reduce(&mut self.runtime, effects, origin)?;
        self.project(events)
    }

    fn refresh(&mut self, effects: Vec<Effect>) -> Result<(), ()> {
        let events = self.tools.reduce(&mut self.runtime, effects, Origin::default())?;
        self.project(events)
    }

    fn project(&mut self, events: Vec<(Event, Origin)>) -> Result<(), ()> {
        let (root, problems) = self.runtime.tree();
        let mut snapshot = Snapshot::default();
        let parsed = self.runtime.parsed();
        for problem in parsed.errors.iter().chain(&problems) {
            snapshot.diagnostics.push((problem.code, problem.statement_id.clone().unwrap_or_default()));
        }
        snapshot.diagnostics.extend(self.tools.diagnostics.iter().cloned());
        if let Some(root) = root.as_ref() {
            snapshot.push(root, NO_PARENT, "root", "root", None, &self.runtime)?;
        }

        self.events.clear();
        for (event, origin) in events {
            if event.kind == "continue_conversation" || self.allowed_actions.contains(&event.kind) {
                let context_json = event.params.get("context").map(|v| v.to_json().to_string()).unwrap_or_default();
                self.events.push(HostEvent {
                    origin,
                    action: event.kind,
                    params_json: Value::Map(event.params).to_json().to_string(),
                    message: event.message,
                    context_json,
                    form_json: event.form_state.to_json().to_string(),
                    form_name: event.form_name.unwrap_or_default(),
                });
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
                slots = &["fields", "buttons", "children"];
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
                node.interaction = Interaction::Field {
                    form: form.map(str::to_owned), name: name.to_owned(), binding,
                    rules: element.props.get("rules").map(rules::parse).unwrap_or_default(),
                };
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
pub unsafe extern "C" fn ouwx_runtime_edit(
    session: *mut Session,
    patch: Text,
    byte_limit: usize,
) -> u32 {
    guarded(|| {
        let result = unsafe { session.as_mut() }.ok_or(())?
            .apply_edit(unsafe { patch.read() }?, byte_limit)?;
        Ok(match result {
            EditOutcome::Applied => 1,
            EditOutcome::TooLarge => 2,
            EditOutcome::PendingMutation => 3,
        })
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
            component: Text::from(&value.origin.component),
            statement: Text::from(&value.origin.statement),
            action: Text::from(&value.action),
            params_json: Text::from(&value.params_json),
            message: Text::from(&value.message),
            context_json: Text::from(&value.context_json),
            form_json: Text::from(&value.form_json),
            form_name: Text::from(&value.form_name),
        })
    })
}

#[repr(C)]
#[derive(Default)]
pub struct ToolView {
    id: u64,
    statement: Text,
    name: Text,
    arguments: Text,
    mutation: bool,
    confirmed: bool,
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_allow_tool(session: *mut Session, name: Text, mutation: bool) -> bool {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        session.tools.allow(unsafe { name.read() }?, mutation);
        Ok(true)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_allow_action(session: *mut Session, name: Text) -> bool {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        session.allowed_actions.insert(unsafe { name.read() }?.to_owned());
        Ok(true)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_tool_tick(session: *mut Session, millis: u64) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let Some(events) = session.tools.advance(&mut session.runtime, millis)? else { return Ok(2) };
        session.project(events)?;
        Ok(1)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_set_clock(session: *mut Session, millis: u64) {
    guarded(|| {
        unsafe { session.as_mut() }.ok_or(())?.tools.set_time(millis);
        Ok(())
    });
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_tool_count(session: *const Session) -> usize {
    guarded(|| Ok(unsafe { session.as_ref() }.ok_or(())?.tools.pending.len()))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_tool(session: *const Session, index: usize) -> ToolView {
    guarded(|| {
        let session = unsafe { session.as_ref() }.ok_or(())?;
        let value = session.tools.pending.values().nth(index).ok_or(())?;
        Ok(ToolView {
            id: value.id,
            statement: Text::from(&value.statement),
            name: Text::from(&value.tool),
            arguments: Text::from(&value.args),
            mutation: value.mutation,
            confirmed: value.confirmed,
        })
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_confirm_tool(session: *mut Session, id: u64, approved: bool) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let result = session.tools.confirm(&mut session.runtime, id, approved)?;
        let Some(events) = result else { return Ok(2) };
        session.project(events)?;
        Ok(1)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_complete_tool(
    session: *mut Session, id: u64, success: bool, payload: Text,
) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let payload = if success {
            if payload.size > tools::MAX_JSON_BYTES {
                return Ok(2);
            }
            let Ok(value) = (unsafe { payload.read() }) else { return Ok(2) };
            value
        } else {
            ""
        };
        let result = session.tools.complete(&mut session.runtime, id, success, payload)?;
        let Some(events) = result else { return Ok(2) };
        session.project(events)?;
        Ok(1)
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
    fn invalid_text_fields_prevent_submission() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "root = Stack([field, actions])\n",
            "field = Input(\"name\", \"Name\", \"text\", {required: true})\n",
            "actions = Buttons([Button(\"Send\")])\n",
        ), 2).unwrap();
        let button = session.snapshot.nodes.iter().position(|node| node.kind == BUTTON).unwrap();
        session.click(button).unwrap();
        assert!(session.events.is_empty());
        assert!(session.snapshot.diagnostics.iter().any(|(code, _)| *code == "invalid-form-field"));
        let input = session.snapshot.nodes.iter().position(|node| node.kind == INPUT).unwrap();
        session.input(input, "Ari").unwrap();
        session.click(button).unwrap();
        assert_eq!(session.events.len(), 1);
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
    #[test]
    fn a_timed_out_request_rejects_late_and_duplicate_results() {
        let mut session = Session::new().unwrap();
        session.tools.allow("fetch", false);
        session.tools.set_time(10_000);
        session.ingest(concat!(
            "root = Stack([label])\n",
            "query = Query(\"fetch\", {}, {text: \"Default\"})\n",
            "label = TextContent(query.text)\n",
        ), 2).unwrap();
        let id = *session.tools.pending.first_key_value().unwrap().0;
        assert!(session.tools.advance(&mut session.runtime, 39_999).unwrap().is_none());
        let events = session.tools.advance(&mut session.runtime, 40_000).unwrap().unwrap();
        session.project(events).unwrap();
        assert!(session.tools.pending.is_empty());
        assert!(session.tools.complete(&mut session.runtime, id, true, "{}").unwrap().is_none());
        assert_eq!(session.snapshot.nodes[1].text, "Default");
        assert!(session.snapshot.diagnostics.iter().any(|(code, _)| *code == "tool-timeout"));
    }

    #[test]
    fn a_failed_dependency_blocks_fresh_reads_until_retry_succeeds() {
        let mut session = Session::new().unwrap();
        session.tools.allow("upstream", false);
        session.tools.allow("downstream", false);
        session.ingest(concat!(
            "$version = 1\n",
            "root = Stack([label, retry])\n",
            "up = Query(\"upstream\", {}, {})\n",
            "down = Query(\"downstream\", {source: up.value, version: $version}, {})\n",
            "label = TextContent(down.name)\n",
            "retry = Button(\"Retry\", @Run(up))\n",
        ), 2).unwrap();

        fn respond(session: &mut Session, tool: &str, success: bool, result: &str) {
            let id = session.tools.pending.values().find(|request| request.tool == tool).unwrap().id;
            let events = session.tools.complete(&mut session.runtime, id, success, result).unwrap().unwrap();
            session.project(events).unwrap();
        }

        respond(&mut session, "upstream", true, r#"{"value":1}"#);
        respond(&mut session, "downstream", true, r#"{"name":"Earlier"}"#);
        session.click(2).unwrap();
        let effects = session.runtime.write("$version", Value::Num(2.0));
        session.refresh(effects).unwrap();
        let stale = session.tools.pending.values().find(|request| request.tool == "downstream").unwrap().id;
        respond(&mut session, "upstream", false, "unavailable");
        assert!(session.tools.complete(&mut session.runtime, stale, true, "{}").unwrap().is_none());
        let effects = session.runtime.write("$version", Value::Num(3.0));
        session.refresh(effects).unwrap();
        assert!(session.tools.pending.is_empty());
        assert_eq!(session.snapshot.nodes[1].text, "Earlier");
        session.click(2).unwrap();
        respond(&mut session, "upstream", true, r#"{"value":2}"#);
        respond(&mut session, "downstream", true, r#"{"name":"Recovered"}"#);
        assert_eq!(session.snapshot.nodes[1].text, "Recovered");
    }

    #[test]
    fn an_edit_cannot_replace_a_pending_mutation_plan() {
        let mut session = Session::new().unwrap();
        session.tools.allow("save", true);
        session.ingest(concat!(
            "root = Stack([submit])\n",
            "save = Mutation(\"save\", {})\n",
            "submit = Button(\"Save\", Action([@Run(save), @ToAssistant(\"Saved\")]))\n",
        ), 2).unwrap();
        session.click(1).unwrap();
        let id = *session.tools.pending.first_key_value().unwrap().0;
        assert_eq!(session.apply_edit("submit = null", 1024).unwrap(), EditOutcome::PendingMutation);
        let events = session.tools.confirm(&mut session.runtime, id, false).unwrap().unwrap();
        session.project(events).unwrap();
        assert!(session.events.is_empty());
        assert_eq!(session.apply_edit("submit = null", 1024).unwrap(), EditOutcome::Applied);
    }

    #[test]
    fn enabled_url_actions_still_reject_non_http_schemes() {
        let mut session = Session::new().unwrap();
        session.allowed_actions.insert("open_url".into());
        session.ingest(concat!(
            "root = Stack([submit])\n",
            "submit = Button(\"Open\", @OpenUrl(\"file:///page\"))\n",
        ), 2).unwrap();
        session.click(1).unwrap();
        assert!(session.events.is_empty());
        assert!(session.snapshot.diagnostics.iter().any(|(code, _)| *code == "unsupported-action"));
    }

    #[test]
    fn form_events_include_only_data_from_their_scope() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "$private = \"page value\"\n",
            "root = Stack([profile, outside])\n",
            "profile = Form(\"ticket\", Buttons([inside]), [FormControl(\"Detail\", line)])\n",
            "line = Input(\"detail\")\n",
            "inside = Button(\"Submit\")\n",
            "outside = Button(\"Outside\")\n",
        ), 2).unwrap();
        let index = |session: &Session, id| session.snapshot.nodes.iter()
            .position(|node| node.statement == id).unwrap();
        session.click(index(&session, "inside")).unwrap();
        assert_eq!(session.events[0].form_json, "{}");
        session.input(index(&session, "line"), "form value").unwrap();
        session.click(index(&session, "outside")).unwrap();
        assert_eq!(session.events[0].form_json, r#"{"$private":"page value"}"#);
        session.click(index(&session, "inside")).unwrap();
        assert_eq!(session.events[0].form_json, r#"{"ticket":{"detail":{"componentType":"input","value":"form value"}}}"#);
    }

    #[test]
    fn editing_a_fenced_document_cannot_import_declarations_from_surrounding_prose() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "\x60\x60\x60openui\nroot = Stack([label])\nlabel = TextContent(\"Before\")\n\x60\x60\x60\n",
            "root = Stack([outside])\noutside = TextContent(\"Prose\")\n",
        ), 2).unwrap();
        assert_eq!(session.snapshot.nodes[1].text, "Before");
        assert_eq!(session.apply_edit("label = TextContent(\"After\")", 1024).unwrap(), EditOutcome::Applied);
        assert_eq!(session.snapshot.nodes[1].text, "After");
    }

}

#[cfg(test)]
mod conformance;
