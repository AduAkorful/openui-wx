#![deny(unsafe_op_in_unsafe_fn)]

use std::collections::{HashMap, HashSet};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{slice, str, sync::Arc};

use openui_lang::parse::parse;
use openui_lang::rules::{self, Rule};
use openui_lang::runtime::{Effect, Event, Runtime};
use openui_lang::value::{Plan, Step};
use openui_lang::{Element, Library, Map, Stream, Value};

mod catalog;
mod native;
mod tools;
use catalog::*;
use native::{NativeComponentSpec, NativeValueView};
use tools::{Origin, Tools};

const SCHEMA: &str = include_str!("../../../schemas/standard.json");
const NO_PARENT: usize = usize::MAX;
const MAX_NODES: usize = 1024;
/// Nodes inside table grid cells. The renderer creates a grid's rows as they scroll into view,
/// so these have a larger budget of their own that does not draw on `MAX_NODES`.
const MAX_GRID_NODES: usize = 4096;

const STACK: u32 = 1;
const ROW: u32 = 2;
const LABEL: u32 = 3;
const INPUT: u32 = 4;
const BUTTON: u32 = 5;
const NATIVE: u32 = 18;
const MARKDOWN: u32 = 19;
const MEDIA: u32 = 20;
const GALLERY: u32 = 21;
const ENTITY_LIST: u32 = 22;
const LIST_ITEM: u32 = 23;
const METRIC: u32 = 24;
const CARD_BLOCK: u32 = 25;
const CARD_ITEM: u32 = 26;
const MODAL: u32 = 27;
const EDITABLE_TABLE: u32 = 28;
const DATE_RANGE: u32 = 29;
const TABLE_GRID: u32 = 30;
const SLIDER_RANGE: u32 = 31;

#[repr(C)]
#[derive(Default)]
pub struct Text {
    data: *const u8,
    size: usize,
}

impl Text {
    fn from(value: &str) -> Self {
        Self {
            data: value.as_ptr(),
            size: value.len(),
        }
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
    component: Text,
    text: Text,
    hint: Text,
    bold: u32,
    flags: u32,
    aux: i32,
    extent: i32,
    upper: i32,
    rows: usize,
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
    url: Text,
}

/// How a toggle group stores its items: CheckBoxGroup and SwitchGroup as a map of names to
/// bools, multiple Chips and OptionCards as a list of values, and single ones as one value.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum ToggleMode {
    Checks,
    Many,
    One,
}

#[derive(Default)]
enum Interaction {
    #[default]
    None,
    // Boxed so the other variants do not carry a field's size.
    Field(Box<Field>),
    Toggle {
        name: String,
        mode: ToggleMode,
    },
    Button {
        form: Option<String>,
        plan: Option<Plan>,
        unsupported: bool,
    },
    CardBlock {
        plan: Option<Plan>,
        unsupported: bool,
    },
}

#[derive(Default)]
struct Node {
    parent: usize,
    kind: u32,
    key: String,
    statement: String,
    component: String,
    text: String,
    hint: String,
    bold: bool,
    flags: u32,
    aux: i32,
    extent: i32,
    /// The upper thumb's tick of a range slider, where `aux` is the lower one.
    upper: i32,
    data: Vec<Vec<Cell>>,
    native_values: Vec<Value>,
    interaction: Interaction,
    /// The node is a table grid's cell or lies inside one.
    in_grid: bool,
}

impl Node {
    fn view(&self) -> NodeView {
        NodeView {
            parent: self.parent,
            kind: self.kind,
            key: Text::from(&self.key),
            statement: Text::from(&self.statement),
            component: Text::from(&self.component),
            text: Text::from(&self.text),
            hint: Text::from(&self.hint),
            bold: self.bold.into(),
            flags: self.flags,
            aux: self.aux,
            extent: self.extent,
            upper: self.upper,
            rows: self.data.len(),
        }
    }
}

#[derive(Default)]
struct Snapshot {
    nodes: Vec<Node>,
    /// How many of `nodes` lie in table grid cells, which draw on `MAX_GRID_NODES`.
    grid_nodes: usize,
    diagnostics: Vec<(&'static str, String)>,
    blocked_forms: HashSet<Option<String>>,
    native_names: Arc<HashSet<String>>,
    /// Upstream's form validation errors, by field: set when a submission is blocked, then
    /// checked again as the field changes or, for text, loses focus.
    field_errors: FieldErrors,
}

type FieldErrors = HashMap<(Option<String>, String), String>;

/// Sets or clears a field's error; returns whether that changed it.
fn set_error(
    errors: &mut FieldErrors,
    key: (Option<String>, String),
    error: Option<String>,
) -> bool {
    match error {
        Some(error) => errors.insert(key, error.clone()).as_ref() != Some(&error),
        None => errors.remove(&key).is_some(),
    }
}

struct HostEvent {
    origin: Origin,
    action: String,
    params_json: String,
    message: String,
    context_json: String,
    form_json: String,
    form_name: String,
    /// The address of an `open_url` action, so hosts need not parse the parameters.
    url: String,
}

pub struct Session {
    stream: Stream,
    source: Option<String>,
    runtime: Runtime,
    snapshot: Snapshot,
    inspection_json: String,
    native_names: Arc<HashSet<String>>,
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
    #[cfg(test)]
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
            inspection_json: String::new(),
            native_names: Arc::default(),
            events: Vec::new(),
            tools: Tools::default(),
            allowed_actions: HashSet::new(),
        }
    }

    fn ingest(&mut self, source: &str, mode: u32) -> Result<(), ()> {
        let (parsed, streaming) = match mode {
            0 => (
                self.stream.push(source, false, self.runtime.library()),
                true,
            ),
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
        let Interaction::Field(field) = &node.interaction else {
            return Err(());
        };
        if node.kind == EDITABLE_TABLE {
            // A save writes the whole edited table as one form field, then asks the assistant,
            // as upstream's Save Changes does.
            let json = serde_json::from_str::<serde_json::Value>(value).map_err(|_| ())?;
            let rows = Value::from_json(&json);
            let Value::List(list) = &rows else {
                return Err(());
            };
            if list.len() > catalog::MAX_TABLE_ROWS {
                return Err(());
            }
            let origin = Origin {
                component: node.key.clone(),
                statement: node.statement.clone(),
            };
            let mut effects = field.write(&mut self.runtime, rows);
            effects.extend(self.runtime.act("Save Changes", Some(&field.name), None));
            let events = self.tools.reduce(&mut self.runtime, effects, origin)?;
            return self.project(events);
        }
        let value = if node.kind == DATE_RANGE {
            date_range_value(value)
        } else if node.kind == DATE && !is_iso_date(value) {
            Value::Null
        } else {
            Value::Str(value.to_owned())
        };
        // As upstream, typing clears a text field's error, and a date is checked as it changes.
        let check = (!field.rules.is_empty()).then(|| {
            let error = if node.kind == INPUT {
                None
            } else {
                field.error_for(&value)
            };
            (field.error_key(), error)
        });
        let effects = field.write(&mut self.runtime, value);
        if let Some((key, error)) = check {
            set_error(&mut self.snapshot.field_errors, key, error);
        }
        self.refresh(effects)
    }

    /// Upstream checks a text field's rules when it loses focus. Returns whether that changed
    /// the field's error.
    fn blur(&mut self, index: usize) -> Result<bool, ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        let Interaction::Field(field) = &node.interaction else {
            return Err(());
        };
        if node.kind != INPUT || field.rules.is_empty() {
            return Ok(false);
        }
        let error = field.error_for(&field.read(&self.runtime));
        if !set_error(&mut self.snapshot.field_errors, field.error_key(), error) {
            return Ok(false);
        }
        self.refresh(Vec::new())?;
        Ok(true)
    }

    /// Moves both thumbs of a range slider; the lower tick comes first in the written value.
    fn select_range(&mut self, index: usize, low: usize, high: usize) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        let Interaction::Field(field) = &node.interaction else {
            return Err(());
        };
        let (Some(range), SLIDER_RANGE) = (&field.range, node.kind) else {
            return Err(());
        };
        let (low, high) = (low.min(high), low.max(high));
        let (Some(low), Some(high)) = (range.value(low), range.value(high)) else {
            return Ok(());
        };
        let value = Value::List(vec![Value::Num(low), Value::Num(high)]);
        let check = (!field.rules.is_empty()).then(|| (field.error_key(), field.error_for(&value)));
        let effects = field.write(&mut self.runtime, value);
        if let Some((key, error)) = check {
            set_error(&mut self.snapshot.field_errors, key, error);
        }
        self.refresh(effects)
    }

    fn select(&mut self, index: usize, selection: usize) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        if node.kind == SLIDER_RANGE {
            // One tick cannot describe two thumbs; select_range moves them.
            return Err(());
        }
        // As upstream, a choice is checked against its rules as it changes.
        let mut check = None;
        let effects = match &node.interaction {
            Interaction::Field(field) if node.kind == MODAL => {
                field.write(&mut self.runtime, Value::Bool(selection != 0))
            }
            Interaction::Field(field) => {
                if field.disabled_options.contains(&selection) {
                    return Ok(());
                }
                let value = if let Some(range) = &field.range {
                    let Some(value) = range.value(selection) else {
                        return Ok(());
                    };
                    Value::List(vec![Value::Num(value)])
                } else if selection == usize::MAX {
                    Value::Null
                } else {
                    let Some(value) = field.options.get(selection) else {
                        return Ok(());
                    };
                    Value::Str(value.clone())
                };
                if !field.rules.is_empty() {
                    check = Some((field.error_key(), field.error_for(&value)));
                }
                field.write(&mut self.runtime, value)
            }
            Interaction::Toggle { name, mode } => {
                if node.flags & DISABLED != 0 {
                    return Ok(());
                }
                let group = self.snapshot.nodes.get(node.parent).ok_or(())?;
                let Interaction::Field(field) = &group.interaction else {
                    return Err(());
                };
                let current = field.read(&self.runtime);
                let value = if *mode == ToggleMode::One {
                    // As in a radio group, choosing again or clearing leaves the choice alone.
                    if selection == 0 {
                        return Ok(());
                    }
                    Value::Str(name.clone())
                } else if *mode == ToggleMode::Many {
                    let Value::List(mut values) = (if current.is_null() {
                        field.default.clone()
                    } else {
                        current
                    }) else {
                        return Err(());
                    };
                    values.retain(|value| value.as_str() != Some(name));
                    if selection != 0 {
                        values.push(Value::Str(name.clone()));
                    }
                    Value::List(values)
                } else {
                    let mut values = match current {
                        Value::Map(values) => values,
                        _ => openui_lang::value::Map::new(),
                    };
                    if let Value::Map(defaults) = &field.default {
                        for (name, value) in defaults {
                            values.entry(name.clone()).or_insert_with(|| value.clone());
                        }
                    }
                    values.insert(name.clone(), Value::Bool(selection != 0));
                    Value::Map(values)
                };
                if !field.rules.is_empty() {
                    check = Some((field.error_key(), field.error_for(&value)));
                }
                field.write(&mut self.runtime, value)
            }
            _ => return Err(()),
        };
        if let Some((key, error)) = check {
            set_error(&mut self.snapshot.field_errors, key, error);
        }
        self.refresh(effects)
    }

    fn click(&mut self, index: usize) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        if node.flags & (ICON_BUTTON | CARD_ACTION) != 0 && self.source.is_none() {
            self.events.clear();
            return Ok(());
        }
        let Interaction::Button {
            form,
            plan,
            unsupported,
        } = &node.interaction
        else {
            return Err(());
        };
        let unsupported_step = plan.as_ref().is_some_and(|plan| {
            plan.steps.iter().any(|step| match step {
                Step::Run { mutation, .. } => {
                    self.source.is_none() || (*mutation && self.tools.mutation_pending())
                }
                Step::ToAssistant { .. } | Step::Set { .. } | Step::Reset { .. } => false,
                Step::Custom { name, .. } => !self.allowed_actions.contains(name),
                Step::OpenUrl { url } => {
                    !self.allowed_actions.contains("open_url") || !web_url(url)
                }
            })
        });
        let needs_validation = self.snapshot.blocked_forms.contains(form);
        // Upstream's validateForm: every field of the form is checked, and each keeps its error.
        let mut verdicts = Vec::new();
        let invalid_fields: Vec<_> = self
            .snapshot
            .nodes
            .iter()
            .filter_map(|field| {
                let Interaction::Field(spec) = &field.interaction else {
                    return None;
                };
                if &spec.form != form || spec.rules.is_empty() {
                    return None;
                }
                let error = spec.error_for(&spec.value);
                let invalid = error.is_some();
                verdicts.push((spec.error_key(), error));
                invalid.then(|| field.statement.clone())
            })
            .collect();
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
        for (key, error) in verdicts {
            set_error(&mut self.snapshot.field_errors, key, error);
        }
        if !invalid_fields.is_empty() {
            self.refresh(Vec::new())?;
            self.snapshot.diagnostics.extend(
                invalid_fields
                    .into_iter()
                    .map(|statement| ("invalid-form-field", statement)),
            );
            return Ok(());
        }
        let origin = Origin {
            component: node.key.clone(),
            statement: node.statement.clone(),
        };
        let mut effects = Vec::new();
        for field in &self.snapshot.nodes {
            let Interaction::Field(field) = &field.interaction else {
                continue;
            };
            if &field.form == form
                && field.read(&self.runtime).is_null()
                && !field.default.is_null()
            {
                effects.extend(field.write(&mut self.runtime, field.default.clone()));
            }
        }
        effects.extend(self.runtime.act(&node.text, form.as_deref(), plan.as_ref()));
        let events = self.tools.reduce(&mut self.runtime, effects, origin)?;
        self.project(events)
    }

    /// Follows a link in the Markdown at node `index`. The link must appear in that node's
    /// source, be a web address without credentials, and the host must allow `open_url`;
    /// otherwise the request is reported as `unsupported-action`. A link carries no form data.
    fn follow_link(&mut self, index: usize, url: &str) -> Result<(), ()> {
        let node = self.snapshot.nodes.get(index).ok_or(())?;
        // MarkDownRenderer and TextContent render Markdown links, and so does the inline
        // Markdown of upstream's card text.
        if node.kind != MARKDOWN
            && node.flags & MARKDOWN_LABEL == 0
            && !INLINE_MARKDOWN.contains(&node.component.as_str())
        {
            return Err(());
        }
        let origin = Origin {
            component: node.key.clone(),
            statement: node.statement.clone(),
        };
        let linked = mentions_link(&node.text, url)
            || mentions_link(&node.hint, url)
            || node
                .data
                .iter()
                .flatten()
                .any(|cell| mentions_link(&cell.text, url));
        self.refresh(Vec::new())?;
        if !linked || !self.allowed_actions.contains("open_url") || !web_url(url) {
            self.snapshot
                .diagnostics
                .push(("unsupported-action", origin.statement));
            return Ok(());
        }
        let mut params = Map::new();
        params.insert("url".into(), Value::Str(url.to_owned()));
        self.events.push(HostEvent {
            origin,
            action: "open_url".into(),
            params_json: Value::Map(params).to_json().to_string(),
            message: String::new(),
            context_json: String::new(),
            form_json: "{}".into(),
            form_name: String::new(),
            url: url.to_owned(),
        });
        Ok(())
    }

    fn refresh(&mut self, effects: Vec<Effect>) -> Result<(), ()> {
        let events = self
            .tools
            .reduce(&mut self.runtime, effects, Origin::default())?;
        self.project(events)
    }

    fn project(&mut self, events: Vec<(Event, Origin)>) -> Result<(), ()> {
        let (root, problems) = self.runtime.tree();
        let mut snapshot = Snapshot {
            native_names: Arc::clone(&self.native_names),
            field_errors: self.snapshot.field_errors.clone(),
            ..Snapshot::default()
        };
        let parsed = self.runtime.parsed();
        for problem in parsed.errors.iter().chain(&problems) {
            snapshot.diagnostics.push((
                problem.code,
                problem.statement_id.clone().unwrap_or_default(),
            ));
        }
        snapshot
            .diagnostics
            .extend(self.tools.diagnostics.iter().cloned());
        if let Some(root) = root.as_ref() {
            snapshot.push(root, NO_PARENT, "root", "root", None, &self.runtime)?;
        }
        // An error lasts only as long as its field.
        let fields: HashSet<_> = snapshot
            .nodes
            .iter()
            .filter_map(|node| match &node.interaction {
                Interaction::Field(field) => Some(field.error_key()),
                _ => None,
            })
            .collect();
        snapshot.field_errors.retain(|key, _| fields.contains(key));

        self.events.clear();
        for (event, origin) in events {
            if event.kind == "continue_conversation" || self.allowed_actions.contains(&event.kind) {
                let context_json = event
                    .params
                    .get("context")
                    .map(|v| v.to_json().to_string())
                    .unwrap_or_default();
                let url = match event.params.get("url") {
                    Some(Value::Str(url)) if event.kind == "open_url" => url.clone(),
                    _ => String::new(),
                };
                self.events.push(HostEvent {
                    origin,
                    action: event.kind,
                    params_json: Value::Map(event.params).to_json().to_string(),
                    message: event.message,
                    context_json,
                    form_json: event.form_state.to_json().to_string(),
                    form_name: event.form_name.unwrap_or_default(),
                    url,
                });
            }
        }
        self.snapshot = snapshot;
        Ok(())
    }
}

/// Whether `url` appears in Markdown `text` as a whole link destination: inside `[text](url)`,
/// as an `<url>` autolink, or as a bare address, which GitHub Flavored Markdown links when it
/// ends at a space or trailing punctuation. A bare `www.` address opens as `http://www.`.
/// Components whose text upstream renders through its InlineMarkdownRenderer.
const INLINE_MARKDOWN: [&str; 6] = [
    "Text",
    "BoldText",
    "IconText",
    "ImageText",
    "ImageTextLarge",
    "EntityList",
];

/// Upstream's getMetricSubtextTone: a metric subtext's leading sign colours it.
fn metric_subtext_tone(variant: &str, subtext: &str) -> &'static str {
    if variant != "metric" {
        ""
    } else if subtext.starts_with('+') {
        "positive"
    } else if subtext.starts_with('-') {
        "negative"
    } else {
        ""
    }
}

fn mentions_link(text: &str, url: &str) -> bool {
    let ends_link = |rest: &str| {
        rest.chars().next().is_none_or(|next| {
            next.is_whitespace()
                || matches!(
                    next,
                    ')' | '>'
                        | ']'
                        | '"'
                        | '\''
                        | '.'
                        | ','
                        | ':'
                        | ';'
                        | '!'
                        | '?'
                        | '*'
                        | '_'
                        | '~'
                )
        })
    };
    let found = |needle: &str| {
        !needle.is_empty()
            && text
                .match_indices(needle)
                .any(|(start, _)| ends_link(&text[start + needle.len()..]))
    };
    found(url)
        || url
            .strip_prefix("http://")
            .is_some_and(|rest| rest.starts_with("www.") && found(rest))
}

/// Whether `url` is an http or https address with a host and no credentials, the only links
/// the host is asked to open.
fn web_url(url: &str) -> bool {
    url::Url::parse(url).is_ok_and(|url| {
        matches!(url.scheme(), "http" | "https")
            && url.has_host()
            && url.username().is_empty()
            && url.password().is_none()
    })
}

// Upstream marks a FormControl's label as required when its input's rules say
// `required: true`, the same test its validation makes.
fn requires_value(form_control: &Element) -> bool {
    let Some(Value::Element(input)) = form_control.props.get("input") else {
        return false;
    };
    matches!(input.props.get("rules"), Some(Value::Map(rules)) if rules.get("required") == Some(&Value::Bool(true)))
}

/// Upstream's CompositeCardBlock sizes what its cards hold alike: body text at xs, condensed
/// charts 180 tall, and small lists, tags and buttons, with entity lists losing their header
/// and footer. It applies to the card's own body and footer parts, not to what they nest.
fn compact_part(element: &Element, body: bool) -> Option<Element> {
    let (key, value) = match element.name.as_str() {
        "Text" | "BoldText" if body => ("size", Value::Str("xs".to_owned())),
        "AreaChartCondensed" | "BarChartCondensed" | "LineChartCondensed" => {
            ("height", Value::Num(180.0))
        }
        "ListBlock" | "EntityList" | "Button" => ("size", Value::Str("small".to_owned())),
        "TagBlock" => ("size", Value::Str("sm".to_owned())),
        _ => return None,
    };
    let mut compact = element.clone();
    compact.props.insert(key.to_owned(), value);
    if element.name == "EntityList" {
        compact.props.shift_remove("header");
        compact.props.shift_remove("footer");
    }
    Some(compact)
}

fn prop<'a>(element: &'a Element, key: &str) -> &'a str {
    element.props.get(key).and_then(Value::as_str).unwrap_or("")
}

impl Snapshot {
    /// Whether a node under `parent` lies in a table grid's cells.
    fn in_grid(&self, parent: usize) -> bool {
        self.nodes
            .get(parent)
            .is_some_and(|node| node.kind == TABLE_GRID || node.in_grid)
    }

    /// How many more nodes fit under `parent`, from the grid budget or the general one.
    fn room(&self, parent: usize) -> usize {
        if self.in_grid(parent) {
            MAX_GRID_NODES.saturating_sub(self.grid_nodes)
        } else {
            MAX_NODES.saturating_sub(self.nodes.len() - self.grid_nodes)
        }
    }

    /// Appends a node, counting it against the budget its parent draws on.
    fn add(&mut self, mut node: Node) {
        node.in_grid = self.in_grid(node.parent);
        self.grid_nodes += usize::from(node.in_grid);
        self.nodes.push(node);
    }

    fn push(
        &mut self,
        element: &Element,
        parent: usize,
        slot: &str,
        occurrence: &str,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        if self.room(parent) == 0 {
            return Err(());
        }
        let composite = |node: Option<&Node>| {
            node.is_some_and(|node| node.kind == CARD_ITEM && node.component == "CompositeCardItem")
        };
        let owner = self.nodes.get(parent);
        let location = if composite(owner) && slot == "body" {
            Some(true)
        } else if owner.is_some_and(|node| node.component == "Footer")
            && composite(owner.and_then(|node| self.nodes.get(node.parent)))
        {
            Some(false)
        } else {
            None
        };
        let compacted = location.and_then(|body| compact_part(element, body));
        let element = compacted.as_ref().unwrap_or(element);
        let index = self.nodes.len();
        let parent_key = self.nodes.get(parent).map_or("", |node| node.key.as_str());
        let mut node = Node {
            parent,
            kind: LABEL,
            key: format!("{parent_key}/{slot}:{}:{occurrence}", element.name),
            statement: element.statement.clone().unwrap_or_default(),
            component: element.name.clone(),
            ..Node::default()
        };

        let layout = |default_row| match prop(element, "direction") {
            "row" => ROW,
            "column" => STACK,
            _ if default_row => ROW,
            _ => STACK,
        };
        let mut slots: &[&str] = &[];
        let mut form_name = form;
        let mut card_item = false;
        let mut carousel = false;
        let mut table_grid = false;
        match element.name.as_str() {
            "Stack" | "Card" => {
                node.kind = layout(false);
                slots = &["children"];
                flex_layout(element, &mut node);
            }
            "Accordion" | "Steps" => {
                node.kind = STACK;
                slots = &["items"];
            }
            "AccordionItem" if slot == "items" => {
                node.kind = ACCORDION_PAGE;
                node.text = prop(element, "trigger").to_owned();
                slots = &["content"];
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
                node.hint = prop(element, "hint").to_owned();
                if requires_value(element) {
                    node.flags |= REQUIRED;
                }
                // Upstream shows the field's validation error in place of the hint.
                if let Some(Value::Element(input)) = element.props.get("input")
                    && let Some(error) = self
                        .field_errors
                        .get(&(form.map(str::to_owned), prop(input, "name").to_owned()))
                {
                    node.data.push(vec![Cell::label(error.clone())]);
                }
                slots = &["input"];
            }
            "CardHeader" => {
                node.text = prop(element, "title").to_owned();
                let subtitle = prop(element, "subtitle");
                if !subtitle.is_empty() {
                    if !node.text.is_empty() {
                        node.text.push('\n');
                    }
                    node.text.push_str(subtitle);
                }
                node.bold = true;
            }
            "InlineHeader" => {
                node.text = text_pair(prop(element, "heading"), prop(element, "description"));
                node.bold = true;
            }
            "Callout" | "TextCallout" => {
                let visible = match element.props.get("visible") {
                    Some(Value::Bind(target)) => runtime.store().get(target),
                    value => value,
                };
                if matches!(visible, Some(Value::Bool(false))) {
                    return Ok(());
                }
                node.text = text_pair(prop(element, "title"), prop(element, "description"));
                node.hint = callout_tone(prop(element, "variant")).to_owned();
            }
            "StepsItem" => {
                node.text = text_pair(prop(element, "title"), prop(element, "details"));
            }
            "CodeBlock" => {
                node.kind = CODE;
                node.text = prop(element, "codeString").to_owned();
                node.hint = prop(element, "language").to_owned();
            }
            "TagBlock" => {
                let tags: Vec<_> = items(element, "tags")
                    .iter()
                    .filter_map(Value::as_str)
                    .collect();
                node.text = tags.join(" · ");
                node.data = tags.iter().map(|tag| vec![Cell::label(*tag)]).collect();
                node.extent = tag_size(prop(element, "size"));
            }
            "Image" | "ImageBlock" | "ImageText" | "ImageTextLarge" | "Icon" | "IconText" => {
                self.media(element, &mut node);
            }
            "ImageGallery" => self.gallery(element, &mut node),
            "EntityList" => self.entity_list(element, &mut node),
            "ListBlock" => {
                node.kind = STACK;
                node.flags |= LIST_BLOCK;
                if prop(element, "variant") == "image" {
                    node.flags |= LIST_IMAGE;
                }
                if prop(element, "size") == "small" {
                    node.flags |= LIST_SMALL;
                }
                if items(element, "items").len() > MAX_LIST_ITEMS {
                    self.diagnostics
                        .push(("list-size-limit", node.statement.clone()));
                }
                slots = &["items"];
            }
            "ListItem" if parent != NO_PARENT && self.nodes[parent].flags & LIST_BLOCK != 0 => {
                self.list_item(element, &mut node, parent);
            }
            "MetricIndicatorInline" | "MetricIndicatorWithStrikethrough" => {
                self.metric(element, &mut node)
            }
            "SnippetCardBlock" | "OverviewCardBlock" | "ContextCardBlock"
            | "CompositeCardBlock" | "VisualCardBlock" => {
                self.card_block(element, &mut node);
                slots = &["items"];
            }
            "SnippetCardItem" | "OverviewCardItem" | "ContextCardItem" | "CompositeCardItem"
            | "VisualCardItem"
                if parent != NO_PARENT && self.nodes[parent].kind == CARD_BLOCK =>
            {
                node.kind = CARD_ITEM;
                slots = match element.name.as_str() {
                    "SnippetCardItem" => {
                        node.flags |= CARD_SNIPPET;
                        &["lhs", "rhs"]
                    }
                    "OverviewCardItem" => &["top", "bottom"],
                    "ContextCardItem" => {
                        // A background image replaces the tint upstream.
                        if prop(element, "bgColor") == "gray"
                            && prop(element, "bgImageSrc").is_empty()
                        {
                            node.flags |= CARD_TINT;
                        }
                        &["title"]
                    }
                    "CompositeCardItem" => &["header", "body"],
                    _ => &["tag", "body"],
                };
                card_item = true;
            }
            "MarkDownRenderer" => {
                node.kind = MARKDOWN;
                node.text = self.bounded_markdown(prop(element, "textMarkdown"), &node.statement);
                node.hint = prop(element, "variant").to_owned();
            }
            "TextContent" => {
                node.text = self.bounded_markdown(prop(element, "text"), &node.statement);
                node.hint = prop(element, "size").to_owned();
                node.bold = matches!(prop(element, "size"), "small-heavy" | "large-heavy");
                node.flags |= MARKDOWN_LABEL;
            }
            "Label" => node.text = prop(element, "text").to_owned(),
            "Tag" => {
                node.text = prop(element, "text").to_owned();
                node.hint = callout_tone(prop(element, "variant")).to_owned();
                node.extent = tag_size(prop(element, "size"));
                let (name, category) = self.icon_props(element, &node.statement);
                if !name.is_empty() || !category.is_empty() {
                    // One row: the tag's text, then its icon's name and category.
                    node.data = vec![vec![
                        Cell::label(&node.text),
                        Cell::label(name),
                        Cell::label(category),
                    ]];
                }
            }
            "Text" | "BoldText" => {
                let primary = if element.props.contains_key("value") {
                    "value"
                } else {
                    "text"
                };
                node.text = prop(element, primary).to_owned();
                node.hint = prop(element, "subtext").to_owned();
                node.bold = element.name == "BoldText";
                node.data.push(vec![
                    Cell::label(prop(element, "size")),
                    Cell::label(prop(element, "variant")),
                    Cell::label(metric_subtext_tone(
                        prop(element, "subtextVariant"),
                        prop(element, "subtext"),
                    )),
                    Cell::label(prop(element, "subtextVariant")),
                ]);
            }
            "Input"
                if matches!(
                    prop(element, "type"),
                    "" | "text" | "email" | "url" | "number" | "password"
                ) =>
            {
                self.text_field(element, form, runtime, &mut node);
            }
            "TextArea" => self.text_field(element, form, runtime, &mut node),
            "Select" | "RadioGroup" => self.choice(element, form, runtime, &mut node),
            "CheckBoxGroup" | "SwitchGroup" | "Chips" | "OptionCards" => {
                return self.toggles(element, form, runtime, node);
            }
            "Separator" => {
                node.kind = SEPARATOR;
                if prop(element, "orientation") == "vertical" {
                    node.flags |= VERTICAL_LINE;
                    node.key.push_str(":vertical");
                }
                // Upstream's Radix separator is announced unless it is decorative.
                node.aux = i32::from(matches!(
                    element.props.get("decorative"),
                    Some(Value::Bool(true))
                ));
            }
            "Slider" if self.slider(element, form, runtime, &mut node) => {}
            "DatePicker" => self.date_picker(element, form, runtime, &mut node),
            "Table" => table_grid = self.table(element, &mut node),
            "BarChart" | "HorizontalBarChart" | "LineChart" | "AreaChart" | "RadarChart" => {
                self.chart(element, &mut node)
            }
            "PieChart" | "RadialChart" | "SingleStackedBarChart" => {
                self.polar_chart(element, &mut node)
            }
            "Modal" => {
                // Upstream unmounts closed modal content, so only an open modal projects children.
                if self.modal(element, &mut node, form, runtime) {
                    slots = &["children"];
                }
            }
            "EditableTable" => self.editable_table(element, &mut node, runtime),
            "Carousel" => {
                self.carousel(element, &mut node);
                carousel = true;
            }
            "Slice" => {
                // Slices are chart data, as upstream renders nothing for one placed alone.
                self.diagnostics
                    .push(("slice-outside-chart", node.statement));
                return Ok(());
            }
            "ScatterChart" => self.scatter_chart(element, &mut node),
            "Tabs" => {
                node.kind = NOTEBOOK;
                slots = &["items"];
            }
            "TabItem" if parent != NO_PARENT && self.nodes[parent].kind == NOTEBOOK => {
                node.kind = PAGE;
                node.text = prop(element, "trigger").to_owned();
                slots = &["content"];
            }
            "Button" | "IconButton" => {
                node.kind = BUTTON;
                node.text = prop(
                    element,
                    if element.name == "IconButton" {
                        "name"
                    } else {
                        "label"
                    },
                )
                .to_owned();
                node.aux = button_style(element);
                if element.name == "IconButton" {
                    node.flags |= ICON_BUTTON;
                    let (name, category) = self.icon_props(element, &node.statement);
                    node.data.push(vec![
                        Cell::label(name),
                        Cell::label(category),
                        Cell {
                            text: String::new(),
                            number: Some(icon_size(prop(element, "size")) as f64),
                        },
                    ]);
                }
                let (plan, unsupported) = match element.props.get("action") {
                    Some(Value::Plan(plan)) => (Some(plan.clone()), false),
                    None | Some(Value::Null) => (None, false),
                    Some(_) => (None, true),
                };
                node.interaction = Interaction::Button {
                    form: form.map(str::to_owned),
                    plan,
                    unsupported,
                };
            }
            _ if self.native_names.contains(&element.name)
                && matches!(slot, "root" | "children" | "content") =>
            {
                let definition = runtime.library().component(&element.name).ok_or(())?;
                if let Some(values) = native::values(element, definition) {
                    node.kind = NATIVE;
                    node.native_values = values;
                } else {
                    // A streamed component may still have unresolved required properties.
                    return Ok(());
                }
            }
            _ => {
                node.text = format!("Unsupported component: {}", element.name);
                self.diagnostics
                    .push(("unsupported-component", node.statement.clone()));
                if slot == "input"
                    || matches!(element.name.as_str(), "Input" | "Slider" | "DatePicker")
                {
                    self.blocked_forms.insert(form.map(str::to_owned));
                }
            }
        }
        self.add(node);
        if card_item {
            self.card_item_prefix(element, index)?;
        }
        for &slot in slots {
            match element.props.get(slot) {
                Some(Value::Element(child)) if self.nodes[index].kind != NOTEBOOK => {
                    let occurrence = child.statement.as_deref().unwrap_or("inline");
                    self.push(child, index, slot, occurrence, form_name, runtime)?;
                }
                Some(Value::List(children)) => {
                    let mut counts = HashMap::new();
                    let list = self.nodes[index].flags & LIST_BLOCK != 0;
                    let cards = self.nodes[index].kind == CARD_BLOCK;
                    let mut card_ids = HashSet::new();
                    let mut list_position = 0;
                    for (position, child) in children.iter().enumerate() {
                        if (list && position >= MAX_LIST_ITEMS)
                            || (cards && position >= MAX_CARD_ITEMS)
                        {
                            break;
                        }
                        let Value::Element(child) = child else {
                            continue;
                        };
                        if list && child.name != "ListItem" {
                            continue;
                        }
                        if cards
                            && child.name.strip_suffix("Item") != element.name.strip_suffix("Block")
                        {
                            continue;
                        }
                        if self.nodes[index].kind == NOTEBOOK && child.name != "TabItem" {
                            continue;
                        }
                        let occurrence = if cards && !prop(child, "id").is_empty() {
                            let id = prop(child, "id");
                            if !card_ids.insert(id) {
                                self.diagnostics.push((
                                    "duplicate-card-id",
                                    child.statement.clone().unwrap_or_default(),
                                ));
                                continue;
                            }
                            format!("card:{}:{id}", id.len())
                        } else if self.nodes[index].kind == NOTEBOOK || element.name == "Accordion"
                        {
                            let name = prop(child, "value");
                            let count = counts.entry(name).or_insert(0);
                            if *count != 0 {
                                self.diagnostics.push((
                                    "duplicate-tab-value",
                                    child.statement.clone().unwrap_or_default(),
                                ));
                                continue;
                            }
                            *count += 1;
                            format!("page:{}:{name}", name.len())
                        } else if let Some(statement) = child.statement.as_deref() {
                            let count = counts.entry(statement).or_insert(0);
                            let occurrence = format!("named:{statement}:{count}");
                            *count += 1;
                            occurrence
                        } else {
                            format!("inline:{position}")
                        };
                        let child_index = self.nodes.len();
                        self.push(child, index, slot, &occurrence, form_name, runtime)?;
                        if list && self.nodes.len() > child_index {
                            list_position += 1;
                            self.nodes[child_index].aux = list_position;
                        }
                        if cards && self.nodes.len() > child_index {
                            self.card_item_action(child, child_index, index, position, form_name);
                        }
                    }
                }
                _ => {}
            }
        }
        if card_item {
            self.card_item_suffix(element, index, form_name, runtime)?;
        }
        if carousel {
            self.carousel_slides(element, index, form_name, runtime)?;
        }
        if table_grid {
            self.table_cells(element, index, form_name, runtime)?;
        }
        if element.name == "Steps" {
            // Each step carries its 1-based position and the step count, so the renderer can
            // number markers and stop the connector at the last step.
            let steps: Vec<_> = (index + 1..self.nodes.len())
                .filter(|&child| {
                    self.nodes[child].parent == index && self.nodes[child].component == "StepsItem"
                })
                .collect();
            let count = i32::try_from(steps.len()).unwrap_or(i32::MAX);
            for (position, child) in steps.into_iter().enumerate() {
                self.nodes[child].aux = i32::try_from(position + 1).unwrap_or(i32::MAX);
                self.nodes[child].extent = count;
            }
        }
        if self.nodes[index].flags & LIST_BLOCK != 0 {
            // Each item carries the list's item count, so the last one drops its divider, and
            // bit 0 says whether any item has a subtitle, which sizes every indicator alike.
            let rows: Vec<_> = (index + 1..self.nodes.len())
                .filter(|&child| {
                    self.nodes[child].parent == index && self.nodes[child].kind == LIST_ITEM
                })
                .collect();
            let subtitles = rows.iter().any(|&row| !self.nodes[row].hint.is_empty());
            let count = i32::try_from(rows.len()).unwrap_or(i32::MAX >> 1);
            for row in rows {
                self.nodes[row].extent = (count << 1) | i32::from(subtitles);
            }
        }
        Ok(())
    }
}

// Handles and borrowed views are private to the C++ adapter and used on one thread.
// Its owner drops a handle following a failed mutation, where state may be partial.
fn guarded<T: Default>(f: impl FnOnce() -> Result<T, ()>) -> T {
    catch_unwind(AssertUnwindSafe(f))
        .ok()
        .and_then(Result::ok)
        .unwrap_or_default()
}

/// Creates a session whose library adds the host's native components. Returns null on failure.
///
/// # Safety
///
/// `components` must point to `count` initialized specs whose texts satisfy the same rule as other
/// `Text` arguments, and stay readable for the duration of the call; it may be null only when
/// `count` is 0.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_new(
    components: *const NativeComponentSpec,
    count: usize,
) -> *mut Session {
    guarded(|| {
        let (library, native_names) = unsafe { native::library(components, count) }?;
        let mut session = Session::with_library(Arc::new(library));
        session.native_names = Arc::new(native_names);
        Ok(Box::into_raw(Box::new(session)))
    })
}

/// Frees a session. Null is ignored.
///
/// # Safety
///
/// `session` must be null or a pointer from `ouwx_runtime_new` that has not already been dropped.
/// It must not be used again afterwards.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_drop(session: *mut Session) {
    guarded(|| {
        if !session.is_null() {
            drop(unsafe { Box::from_raw(session) });
        }
        Ok(())
    });
}

/// Feeds OpenUI Lang source to the session and reprojects it: mode 0 appends a streamed chunk, 1
/// appends the final chunk and ends the stream, and 2 replaces the whole document. Returns false on
/// failure, after which the caller drops the session.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `text` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_ingest(session: *mut Session, text: Text, mode: u32) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }
            .ok_or(())?
            .ingest(unsafe { text.read() }?, mode)?;
        Ok(true)
    })
}

/// Applies an edit patch to the current source. Returns 1 when applied, 2 when the result exceeds
/// `byte_limit`, 3 while a mutation awaits confirmation, and 0 on failure.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `patch` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_edit(
    session: *mut Session,
    patch: Text,
    byte_limit: usize,
) -> u32 {
    guarded(|| {
        let result = unsafe { session.as_mut() }
            .ok_or(())?
            .apply_edit(unsafe { patch.read() }?, byte_limit)?;
        Ok(match result {
            EditOutcome::Applied => 1,
            EditOutcome::TooLarge => 2,
            EditOutcome::PendingMutation => 3,
        })
    })
}

/// Writes a text value typed into the input at node `index`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `value` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_input(
    session: *mut Session,
    index: usize,
    value: Text,
) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }
            .ok_or(())?
            .input(index, unsafe { value.read() }?)?;
        Ok(true)
    })
}

/// Tells the runtime the input at node `index` lost focus, as upstream checks a text field then.
/// Returns 0 if that failed, 1 if nothing changed and 2 if the field's error did, so the host
/// redraws only then.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_blur(session: *mut Session, index: usize) -> u32 {
    guarded(|| {
        let changed = unsafe { session.as_mut() }.ok_or(())?.blur(index)?;
        Ok(if changed { 2 } else { 1 })
    })
}

/// Selects option `value` in the choice control at node `index`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_select(
    session: *mut Session,
    index: usize,
    value: usize,
) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }
            .ok_or(())?
            .select(index, value)?;
        Ok(true)
    })
}

/// Moves both thumbs of range slider `index` to ticks `low` and `high`, in either order.
/// Returns false if the node is not a range slider. Ticks past the last one are ignored.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_select_range(
    session: *mut Session,
    index: usize,
    low: usize,
    high: usize,
) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }
            .ok_or(())?
            .select_range(index, low, high)?;
        Ok(true)
    })
}

#[repr(C)]
pub struct CellView {
    text: Text,
    number: f64,
}

impl Default for CellView {
    fn default() -> Self {
        Self {
            text: Text::default(),
            number: f64::NAN,
        }
    }
}

/// Returns the number of cells in `row` of node `index`, or 0 if either is out of range.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_columns(
    session: *const Session,
    index: usize,
    row: usize,
) -> usize {
    guarded(|| {
        Ok(unsafe { session.as_ref() }
            .ok_or(())?
            .snapshot
            .nodes
            .get(index)
            .ok_or(())?
            .data
            .get(row)
            .ok_or(())?
            .len())
    })
}

/// Returns one data cell of a node. Out-of-range positions return an empty cell.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_cell(
    session: *const Session,
    index: usize,
    row: usize,
    column: usize,
) -> CellView {
    guarded(|| {
        let cell = unsafe { session.as_ref() }
            .ok_or(())?
            .snapshot
            .nodes
            .get(index)
            .ok_or(())?
            .data
            .get(row)
            .ok_or(())?
            .get(column)
            .ok_or(())?;
        Ok(CellView {
            text: Text::from(&cell.text),
            number: cell.number.unwrap_or(f64::NAN),
        })
    })
}

/// Runs the action of the button at node `index`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_click(session: *mut Session, index: usize) -> bool {
    guarded(|| {
        unsafe { session.as_mut() }.ok_or(())?.click(index)?;
        Ok(true)
    })
}

/// Asks to open `url`, a link in the Markdown at node `index`. On success the link becomes an
/// `open_url` event, or an `unsupported-action` diagnostic when it is not allowed.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `url` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_follow_link(
    session: *mut Session,
    index: usize,
    url: Text,
) -> bool {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        session.follow_link(index, unsafe { url.read() }?)?;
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

/// Returns the number of nodes, diagnostics and pending events in the current projection.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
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

/// Returns the projection of node `index`, or an empty view if it is out of range.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_node(session: *const Session, index: usize) -> NodeView {
    guarded(|| {
        Ok(unsafe { session.as_ref() }
            .ok_or(())?
            .snapshot
            .nodes
            .get(index)
            .ok_or(())?
            .view())
    })
}

/// Returns property `property` of the host native component at node `node`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_native_value(
    session: *const Session,
    node: usize,
    property: usize,
) -> NativeValueView {
    guarded(|| {
        let session = unsafe { session.as_ref() }.ok_or(())?;
        let value = session
            .snapshot
            .nodes
            .get(node)
            .ok_or(())?
            .native_values
            .get(property)
            .ok_or(())?;
        Ok(NativeValueView::from(value))
    })
}

/// Returns the reactive state as pretty-printed JSON.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_state(session: *mut Session) -> Text {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let state = Value::Map(session.runtime.store().snapshot()).to_json();
        session.inspection_json = serde_json::to_string_pretty(&state).map_err(|_| ())?;
        Ok(Text::from(&session.inspection_json))
    })
}

/// Returns diagnostic `index` of the current projection.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_diagnostic(
    session: *const Session,
    index: usize,
) -> DiagnosticView {
    guarded(|| {
        let (code, statement) = unsafe { session.as_ref() }
            .ok_or(())?
            .snapshot
            .diagnostics
            .get(index)
            .ok_or(())?;
        Ok(DiagnosticView {
            code: Text::from(code),
            statement: Text::from(statement),
        })
    })
}

/// Returns pending action event `index`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_event(session: *const Session, index: usize) -> EventView {
    guarded(|| {
        let value = unsafe { session.as_ref() }
            .ok_or(())?
            .events
            .get(index)
            .ok_or(())?;
        Ok(EventView {
            component: Text::from(&value.origin.component),
            statement: Text::from(&value.origin.statement),
            action: Text::from(&value.action),
            params_json: Text::from(&value.params_json),
            message: Text::from(&value.message),
            context_json: Text::from(&value.context_json),
            form_json: Text::from(&value.form_json),
            form_name: Text::from(&value.form_name),
            url: Text::from(&value.url),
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

/// Allows the host tool `name`, as a mutation when `mutation` is true.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `name` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_allow_tool(
    session: *mut Session,
    name: Text,
    mutation: bool,
) -> bool {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        session.tools.allow(unsafe { name.read() }?, mutation);
        Ok(true)
    })
}

/// Allows the custom action `name`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `name` must be empty or describe `size` bytes that stay readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_allow_action(session: *mut Session, name: Text) -> bool {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        session
            .allowed_actions
            .insert(unsafe { name.read() }?.to_owned());
        Ok(true)
    })
}

/// Moves the tool clock to `millis`, failing overdue tool requests and running due timers. Returns
/// 1 when the projection changed, 2 when nothing changed, and 0 on failure.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_tool_tick(session: *mut Session, millis: u64) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let Some(events) = session.tools.advance(&mut session.runtime, millis)? else {
            return Ok(2);
        };
        session.project(events)?;
        Ok(1)
    })
}

/// Moves the tool clock forward to `millis` without running timers. The clock never moves back.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_set_clock(session: *mut Session, millis: u64) {
    guarded(|| {
        unsafe { session.as_mut() }
            .ok_or(())?
            .tools
            .set_time(millis);
        Ok(())
    });
}

/// Returns the number of pending tool requests.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_tool_count(session: *const Session) -> usize {
    guarded(|| Ok(unsafe { session.as_ref() }.ok_or(())?.tools.pending.len()))
}

/// Returns pending tool request `index`.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// Strings in the returned view borrow from the session and stay valid until the next call that
/// changes or drops it.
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

/// Records the user's answer to a mutation's confirmation. Returns 1 when it was recorded, 2 for an
/// unknown request, a query or a mutation already confirmed, and 0 on failure.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_confirm_tool(
    session: *mut Session,
    id: u64,
    approved: bool,
) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let result = session.tools.confirm(&mut session.runtime, id, approved)?;
        let Some(events) = result else { return Ok(2) };
        session.project(events)?;
        Ok(1)
    })
}

/// Delivers a tool's result, a JSON payload when `success` is true. Returns 1 when it was
/// delivered, 2 for an unknown or unconfirmed request or an oversized or invalid payload, and 0 on
/// failure.
///
/// # Safety
///
/// `session` must be null or a live pointer from `ouwx_runtime_new` that has not been passed to
/// `ouwx_runtime_drop`, and no other call may use it at the same time.
///
/// `payload` must be empty or describe `size` bytes that stay readable for the duration of the
/// call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ouwx_runtime_complete_tool(
    session: *mut Session,
    id: u64,
    success: bool,
    payload: Text,
) -> u32 {
    guarded(|| {
        let session = unsafe { session.as_mut() }.ok_or(())?;
        let payload = if success {
            if payload.size > tools::MAX_JSON_BYTES {
                return Ok(2);
            }
            let Ok(value) = (unsafe { payload.read() }) else {
                return Ok(2);
            };
            value
        } else {
            ""
        };
        let result = session
            .tools
            .complete(&mut session.runtime, id, success, payload)?;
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
        session
            .ingest(
                "root = Stack([late, label, label])\nlabel = TextContent(\"One\")\n",
                0,
            )
            .unwrap();
        let keys: Vec<_> = session
            .snapshot
            .nodes
            .iter()
            .filter(|node| node.statement == "label")
            .map(|node| node.key.clone())
            .collect();
        assert_eq!(keys.len(), 2);
        assert_ne!(keys[0], keys[1]);

        session
            .ingest("late = TextContent(\"Before\")\n", 1)
            .unwrap();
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
            assert_eq!(
                session.runtime.store().get("$value"),
                Some(&Value::Str("original".into()))
            );
            assert_eq!(
                session
                    .snapshot
                    .diagnostics
                    .iter()
                    .filter(|(code, _)| *code == "unsupported-action")
                    .count(),
                1
            );
        }
    }

    #[test]
    fn invalid_text_fields_prevent_submission() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Stack([field, actions])\n",
                    "field = Input(\"name\", \"Name\", \"text\", {required: true})\n",
                    "actions = Buttons([Button(\"Send\")])\n",
                ),
                2,
            )
            .unwrap();
        let button = session
            .snapshot
            .nodes
            .iter()
            .position(|node| node.kind == BUTTON)
            .unwrap();
        session.click(button).unwrap();
        assert!(session.events.is_empty());
        assert!(
            session
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "invalid-form-field")
        );
        let input = session
            .snapshot
            .nodes
            .iter()
            .position(|node| node.kind == INPUT)
            .unwrap();
        session.input(input, "Ari").unwrap();
        session.click(button).unwrap();
        assert_eq!(session.events.len(), 1);
    }

    #[test]
    fn form_controls_show_upstream_validation_errors_until_fixed() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Form(\"f\", Buttons([Button(\"Send\")]), [name, crust])\n",
                    "name = FormControl(\"Name\", Input(\"name\", \"\", \"text\", {required: true}), \"As on your passport\")\n",
                    "crust = FormControl(\"Crust\", RadioGroup(\"crust\", [RadioItem(\"Thin\", \"\", \"thin\")], null, {required: true}))\n",
                ),
                2,
            )
            .unwrap();
        let find = |session: &Session, kind: u32| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.kind == kind)
                .unwrap()
        };
        let error = |session: &Session, label: &str| {
            let control = session
                .snapshot
                .nodes
                .iter()
                .find(|node| node.text == label)
                .unwrap();
            control.data.first().map(|row| row[0].text.clone())
        };
        assert_eq!(error(&session, "Name"), None);
        session.click(find(&session, BUTTON)).unwrap();
        let required = Some("This field is required".to_owned());
        assert_eq!(error(&session, "Name"), required);
        assert_eq!(error(&session, "Crust"), required);

        // Typing clears a text field's error; leaving it empty brings the error back.
        let input = find(&session, INPUT);
        session.input(input, "Ari").unwrap();
        assert_eq!(error(&session, "Name"), None);
        session.input(input, "").unwrap();
        assert_eq!(error(&session, "Name"), None);
        session.blur(input).unwrap();
        assert_eq!(error(&session, "Name"), required);
        session.input(input, "Ari").unwrap();
        session.blur(input).unwrap();
        assert_eq!(error(&session, "Name"), None);

        // A choice is checked as it changes.
        session.select(find(&session, RADIO), 0).unwrap();
        assert_eq!(error(&session, "Crust"), None);
        session.click(find(&session, BUTTON)).unwrap();
        assert_eq!(session.events.len(), 1);

        // An error goes with its field.
        let input = find(&session, INPUT);
        session.input(input, "").unwrap();
        session.blur(input).unwrap();
        assert_eq!(session.snapshot.field_errors.len(), 1);
        session.apply_edit("name = Separator()", 1 << 20).unwrap();
        assert!(session.snapshot.field_errors.is_empty());
    }

    #[test]
    fn an_unsupported_field_also_prevents_submission() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Stack([field, actions])\n",
                    "field = Slider(\"level\", \"discrete\", 0, 1, 0.00001, null, null, {required: true})\n",
                    "actions = Buttons([Button(\"Send\")])\n",
                ),
                2,
            )
            .unwrap();
        let button = session
            .snapshot
            .nodes
            .iter()
            .position(|node| node.kind == BUTTON)
            .unwrap();
        session.click(button).unwrap();
        assert!(session.events.is_empty());
        assert!(
            session
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-form-validation")
        );
    }
    #[test]
    fn a_timed_out_request_rejects_late_and_duplicate_results() {
        let mut session = Session::new().unwrap();
        session.tools.allow("fetch", false);
        session.tools.set_time(10_000);
        session
            .ingest(
                concat!(
                    "root = Stack([label])\n",
                    "query = Query(\"fetch\", {}, {text: \"Default\"})\n",
                    "label = TextContent(query.text)\n",
                ),
                2,
            )
            .unwrap();
        let id = *session.tools.pending.first_key_value().unwrap().0;
        assert!(
            session
                .tools
                .advance(&mut session.runtime, 39_999)
                .unwrap()
                .is_none()
        );
        let events = session
            .tools
            .advance(&mut session.runtime, 40_000)
            .unwrap()
            .unwrap();
        session.project(events).unwrap();
        assert!(session.tools.pending.is_empty());
        assert!(
            session
                .tools
                .complete(&mut session.runtime, id, true, "{}")
                .unwrap()
                .is_none()
        );
        assert_eq!(session.snapshot.nodes[1].text, "Default");
        assert!(
            session
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "tool-timeout")
        );
    }

    #[test]
    fn a_failed_dependency_blocks_fresh_reads_until_retry_succeeds() {
        let mut session = Session::new().unwrap();
        session.tools.allow("upstream", false);
        session.tools.allow("downstream", false);
        session
            .ingest(
                concat!(
                    "$version = 1\n",
                    "root = Stack([label, retry])\n",
                    "up = Query(\"upstream\", {}, {})\n",
                    "down = Query(\"downstream\", {source: up.value, version: $version}, {})\n",
                    "label = TextContent(down.name)\n",
                    "retry = Button(\"Retry\", @Run(up))\n",
                ),
                2,
            )
            .unwrap();

        fn respond(session: &mut Session, tool: &str, success: bool, result: &str) {
            let id = session
                .tools
                .pending
                .values()
                .find(|request| request.tool == tool)
                .unwrap()
                .id;
            let events = session
                .tools
                .complete(&mut session.runtime, id, success, result)
                .unwrap()
                .unwrap();
            session.project(events).unwrap();
        }

        respond(&mut session, "upstream", true, r#"{"value":1}"#);
        respond(&mut session, "downstream", true, r#"{"name":"Earlier"}"#);
        session.click(2).unwrap();
        let effects = session.runtime.write("$version", Value::Num(2.0));
        session.refresh(effects).unwrap();
        let stale = session
            .tools
            .pending
            .values()
            .find(|request| request.tool == "downstream")
            .unwrap()
            .id;
        respond(&mut session, "upstream", false, "unavailable");
        assert!(
            session
                .tools
                .complete(&mut session.runtime, stale, true, "{}")
                .unwrap()
                .is_none()
        );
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
        session
            .ingest(
                concat!(
                    "root = Stack([submit])\n",
                    "save = Mutation(\"save\", {})\n",
                    "submit = Button(\"Save\", Action([@Run(save), @ToAssistant(\"Saved\")]))\n",
                ),
                2,
            )
            .unwrap();
        session.click(1).unwrap();
        let id = *session.tools.pending.first_key_value().unwrap().0;
        assert_eq!(
            session.apply_edit("submit = null", 1024).unwrap(),
            EditOutcome::PendingMutation
        );
        let events = session
            .tools
            .confirm(&mut session.runtime, id, false)
            .unwrap()
            .unwrap();
        session.project(events).unwrap();
        assert!(session.events.is_empty());
        assert_eq!(
            session.apply_edit("submit = null", 1024).unwrap(),
            EditOutcome::Applied
        );
    }

    #[test]
    fn enabled_url_actions_still_reject_non_http_schemes() {
        let mut session = Session::new().unwrap();
        session.allowed_actions.insert("open_url".into());
        session
            .ingest(
                concat!(
                    "root = Stack([submit])\n",
                    "submit = Button(\"Open\", @OpenUrl(\"file:///page\"))\n",
                ),
                2,
            )
            .unwrap();
        session.click(1).unwrap();
        assert!(session.events.is_empty());
        assert!(
            session
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-action")
        );
    }

    #[test]
    fn markdown_links_open_only_listed_web_addresses_when_allowed() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Stack([notes])\n",
                    "notes = MarkDownRenderer(\"Read [the guide](https://example.com/guide) or [this](file:///etc/passwd).\")\n",
                ),
                2,
            )
            .unwrap();
        let notes = session
            .snapshot
            .nodes
            .iter()
            .position(|node| node.kind == MARKDOWN)
            .unwrap();
        let rejected = |session: &Session| {
            session.events.is_empty()
                && session
                    .snapshot
                    .diagnostics
                    .iter()
                    .any(|(code, statement)| *code == "unsupported-action" && statement == "notes")
        };
        session
            .follow_link(notes, "https://example.com/guide")
            .unwrap();
        assert!(rejected(&session), "open_url is not allowed yet");

        session.allowed_actions.insert("open_url".into());
        session
            .follow_link(notes, "https://example.com/guide")
            .unwrap();
        assert_eq!(session.events.len(), 1);
        assert_eq!(session.events[0].action, "open_url");
        assert_eq!(
            session.events[0].params_json,
            r#"{"url":"https://example.com/guide"}"#
        );
        assert_eq!(session.events[0].origin.statement, "notes");
        assert_eq!(session.events[0].url, "https://example.com/guide");

        session.follow_link(notes, "file:///etc/passwd").unwrap();
        assert!(rejected(&session), "only web addresses open");
        session
            .follow_link(notes, "https://attacker.example")
            .unwrap();
        assert!(rejected(&session), "only links in the source open");
        assert!(session.follow_link(0, "https://example.com/guide").is_err());
    }

    #[test]
    fn markdown_links_match_whole_destinations() {
        assert!(mentions_link("See [it](https://e.x/a).", "https://e.x/a"));
        assert!(mentions_link("See <https://e.x/a>.", "https://e.x/a"));
        assert!(mentions_link("Visit https://e.x/a, then", "https://e.x/a"));
        assert!(mentions_link("Visit www.e.x/a.", "http://www.e.x/a"));
        assert!(mentions_link(
            "[a](https://e.x/a \"title\")",
            "https://e.x/a"
        ));
        assert!(!mentions_link(
            "See [it](https://e.x/abc).",
            "https://e.x/a"
        ));
        assert!(!mentions_link("Visit www.e.x/a.", "https://www.e.x/a"));
        assert!(!mentions_link("plain text", ""));
    }

    #[test]
    fn text_content_links_open_like_markdown_links() {
        let mut session = Session::new().unwrap();
        session.allowed_actions.insert("open_url".into());
        session
            .ingest(
                concat!(
                    "root = Stack([body, plain])\n",
                    "body = TextContent(\"See [the plan](https://example.com/plan).\")\n",
                    "plain = Label(\"[Not a link](https://example.com/plan)\")\n",
                ),
                2,
            )
            .unwrap();
        let index = |statement: &str| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.statement == statement)
                .unwrap()
        };
        let (body, plain) = (index("body"), index("plain"));
        session
            .follow_link(body, "https://example.com/plan")
            .unwrap();
        assert_eq!(session.events.len(), 1);
        assert_eq!(session.events[0].url, "https://example.com/plan");
        assert!(
            session
                .follow_link(plain, "https://example.com/plan")
                .is_err()
        );
    }

    #[test]
    fn card_text_carries_its_metric_tone_and_opens_its_links() {
        let mut session = Session::new().unwrap();
        session.allowed_actions.insert("open_url".into());
        session
            .ingest(
                concat!(
                    "root = Stack([up, down, plain, entities, badge])\n",
                    "up = BoldText(\"number\", \"$12\", \"+8% [why](https://example.com/up)\", \"metric\", \"lg\")\n",
                    "down = Text(\"text\", \"Costs\", \"-3%\", \"metric\")\n",
                    "plain = Text(\"text\", \"Costs\", \"+3%\")\n",
                    "entities = EntityList([{left: \"Docs\", right: \"[open](https://example.com/docs)\"}])\n",
                    "badge = IconText(Icon(\"check\"), \"filled\", \"xl\", \"Done\")\n",
                ),
                2,
            )
            .unwrap();
        let index = |statement: &str| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.statement == statement)
                .unwrap()
        };
        let (up, down, plain) = (index("up"), index("down"), index("plain"));
        let (entities, badge) = (index("entities"), index("badge"));
        let nodes = &session.snapshot.nodes;
        // Upstream colours a metric subtext by its sign, and only a metric subtext.
        assert_eq!(nodes[up].text, "$12");
        assert_eq!(nodes[up].hint, "+8% [why](https://example.com/up)");
        assert!(nodes[up].bold);
        let row = |node: usize| -> Vec<&str> {
            nodes[node].data[0]
                .iter()
                .map(|cell| cell.text.as_str())
                .collect()
        };
        assert_eq!(row(up), ["lg", "number", "positive", "metric"]);
        assert_eq!(row(down), ["sm", "text", "negative", "metric"]);
        assert_eq!(row(plain), ["sm", "text", "", "text"]);
        // A filled IconText is a neutral badge, with upstream's fixed icon size.
        assert_eq!((nodes[badge].aux, nodes[badge].extent), (16, 36));
        assert_eq!(nodes[badge].data[0][2].text, "neutral");
        // Each interaction reports only its own events.
        session.follow_link(up, "https://example.com/up").unwrap();
        assert_eq!(session.events.len(), 1);
        assert_eq!(session.events[0].url, "https://example.com/up");
        session
            .follow_link(entities, "https://example.com/docs")
            .unwrap();
        assert_eq!(session.events.len(), 1);
        assert_eq!(session.events[0].url, "https://example.com/docs");
        // A link the text does not hold is not opened.
        session.follow_link(down, "https://example.com/up").unwrap();
        assert!(session.events.is_empty());
    }

    #[test]
    fn chips_switches_and_option_cards_are_native_toggles() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Form(\"prefs\", Buttons([Button(\"Save\")]), [FormControl(\"Size\", size), FormControl(\"Plan\", plan), FormControl(\"Alerts\", alerts)])\n",
                    "size = Chips(\"size\", \"single\", [ChipItem(\"s\", \"Small\", Icon(\"minus\")), ChipItem(\"m\", \"Medium\"), ChipItem(\"l\", \"Large\", null, true)], null, \"m\")\n",
                    "plan = OptionCards(\"plan\", \"multiple\", [OptionCard(\"a\", \"Standard\", \"Monthly\", Icon(\"star\")), OptionCard(\"b\", \"Team\", null, Image(\"Team photo\", \"asset:team\"))])\n",
                    "alerts = SwitchGroup(\"alerts\", [SwitchItem(\"Email\", \"Daily digest\", \"email\", true)], \"card\")\n",
                ),
                2,
            )
            .unwrap();
        let index = |session: &Session, statement: &str| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.text == statement || node.statement == statement)
                .unwrap()
        };
        fn node<'a>(session: &'a Session, text: &str) -> &'a Node {
            let found = session
                .snapshot
                .nodes
                .iter()
                .find(|node| node.text == text || node.statement == text);
            found.unwrap()
        }
        let (size, plan, alerts) = (
            node(&session, "size"),
            node(&session, "plan"),
            node(&session, "alerts"),
        );
        assert_eq!((size.kind, plan.kind, alerts.kind), (ROW, ROW, STACK));
        assert!(size.key.ends_with(":wrap") && plan.key.ends_with(":wrap"));
        assert_eq!(alerts.extent, FLEX_LAYOUT | 1 << 7, "a card SwitchGroup");
        let small = node(&session, "Small");
        assert_eq!((small.kind, small.aux), (CHIP, 0));
        assert_eq!(small.data[0][0].text, "icon");
        assert_eq!(small.data[0][1].text, "minus");
        assert_eq!(
            node(&session, "Medium").aux,
            1,
            "defaultValue chooses a chip"
        );
        let team = node(&session, "Team");
        assert_eq!(team.kind, OPTION_CARD);
        assert_eq!(team.data[0][0].text, "image");
        assert_eq!(team.data[0][1].text, "asset:team");
        let email = node(&session, "Email");
        assert_eq!(
            (email.kind, email.aux, email.hint.as_str()),
            (SWITCH, 1, "Daily digest")
        );

        // A single choice moves, never clears, and skips a disabled chip.
        session.select(index(&session, "Small"), 1).unwrap();
        assert_eq!(
            (node(&session, "Small").aux, node(&session, "Medium").aux),
            (1, 0)
        );
        session.select(index(&session, "Small"), 0).unwrap();
        assert_eq!(
            node(&session, "Small").aux,
            1,
            "clearing a single choice is ignored"
        );
        session.select(index(&session, "Large"), 1).unwrap();
        assert_eq!(node(&session, "Large").aux, 0);
        session.select(index(&session, "Team"), 1).unwrap();
        session.select(index(&session, "Email"), 0).unwrap();
        session.click(index(&session, "Save")).unwrap();
        assert_eq!(
            session.events[0].form_json,
            concat!(
                r#"{"prefs":{"alerts":{"componentType":"switch-group","value":{"email":false}},"#,
                r#""plan":{"componentType":"option-cards","value":["b"]},"#,
                r#""size":{"componentType":"chips","value":"s"}}}"#
            )
        );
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
        let index = |session: &Session, id| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.statement == id)
                .unwrap()
        };
        session.click(index(&session, "inside")).unwrap();
        assert_eq!(session.events[0].form_json, "{}");
        session
            .input(index(&session, "line"), "form value")
            .unwrap();
        session.click(index(&session, "outside")).unwrap();
        assert_eq!(session.events[0].form_json, r#"{"$private":"page value"}"#);
        session.click(index(&session, "inside")).unwrap();
        assert_eq!(
            session.events[0].form_json,
            r#"{"ticket":{"detail":{"componentType":"input","value":"form value"}}}"#
        );
    }

    #[test]
    fn a_date_range_orders_its_dates_and_submits_both() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Form(\"trip\", Buttons([Button(\"Book\")]), [FormControl(\"Dates\", when)])\n",
                    "when = DatePicker(\"when\", \"range\", {required: true})\n",
                ),
                2,
            )
            .unwrap();
        let index = |session: &Session, kind| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.kind == kind)
                .unwrap()
        };
        let range = index(&session, DATE_RANGE);
        assert!(session.snapshot.nodes[range].key.ends_with(":range"));
        session.click(index(&session, BUTTON)).unwrap();
        assert!(session.events.is_empty());
        assert!(
            session
                .snapshot
                .diagnostics
                .contains(&("invalid-form-field", "when".to_owned()))
        );
        session.input(range, "2026-12-24/2026-12-20").unwrap();
        assert_eq!(session.snapshot.nodes[range].text, "2026-12-20/2026-12-24");
        session.click(index(&session, BUTTON)).unwrap();
        assert_eq!(session.events.len(), 1);
        assert_eq!(
            session.events[0].form_json,
            r#"{"trip":{"when":{"componentType":"date-picker","value":{"from":"2026-12-20","to":"2026-12-24"}}}}"#
        );
        session.input(range, "2026-12-20/").unwrap();
        assert_eq!(session.snapshot.nodes[range].text, "2026-12-20/");
        session.input(range, "/not-a-date").unwrap();
        assert_eq!(session.snapshot.nodes[range].text, "");
    }

    #[test]
    fn a_two_value_slider_selects_an_ordered_range() {
        let mut session = Session::new().unwrap();
        session
            .ingest(
                concat!(
                    "root = Form(\"shop\", Buttons([Button(\"Search\")]), [FormControl(\"Price\", price)])\n",
                    "price = Slider(\"price\", \"continuous\", 0, 100, 5, [80, 20], \"Price\")\n",
                ),
                2,
            )
            .unwrap();
        let index = |session: &Session, kind| {
            session
                .snapshot
                .nodes
                .iter()
                .position(|node| node.kind == kind)
                .unwrap()
        };
        let price = index(&session, SLIDER_RANGE);
        let node = &session.snapshot.nodes[price];
        assert!(node.key.ends_with(":range"));
        assert_eq!((node.aux, node.upper, node.extent), (4, 16, 20));
        assert_eq!(node.hint, "20 \u{2013} 80");
        assert!(
            session.select(price, 3).is_err(),
            "one tick cannot move two thumbs"
        );
        session.select_range(price, 18, 2).unwrap();
        let node = &session.snapshot.nodes[price];
        assert_eq!((node.aux, node.upper), (2, 18));
        assert_eq!(node.hint, "10 \u{2013} 90");
        session.select_range(price, 2, 99).unwrap();
        assert_eq!(
            session.snapshot.nodes[price].upper, 18,
            "a tick past the end is ignored"
        );
        session.click(index(&session, BUTTON)).unwrap();
        assert_eq!(
            session.events[0].form_json,
            r#"{"shop":{"price":{"componentType":"slider","value":[10,90]}}}"#
        );
        let single = {
            let mut session = Session::new().unwrap();
            session
                .ingest(
                    "root = Slider(\"level\", \"continuous\", 0, 10, 1, [3])\n",
                    2,
                )
                .unwrap();
            session.snapshot.nodes[0].kind
        };
        assert_eq!(single, SLIDER);
        assert!(
            session.select_range(0, 0, 1).is_err(),
            "only a range slider takes two ticks"
        );
    }

    #[test]
    fn editing_a_fenced_document_cannot_import_declarations_from_surrounding_prose() {
        let mut session = Session::new().unwrap();
        session.ingest(concat!(
            "\x60\x60\x60openui\nroot = Stack([label])\nlabel = TextContent(\"Before\")\n\x60\x60\x60\n",
            "root = Stack([outside])\noutside = TextContent(\"Prose\")\n",
        ), 2).unwrap();
        assert_eq!(session.snapshot.nodes[1].text, "Before");
        assert_eq!(
            session
                .apply_edit("label = TextContent(\"After\")", 1024)
                .unwrap(),
            EditOutcome::Applied
        );
        assert_eq!(session.snapshot.nodes[1].text, "After");
    }
}

#[cfg(test)]
mod conformance;
