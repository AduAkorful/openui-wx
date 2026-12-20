use super::*;
use openui_lang::value::Map;
use std::hash::{DefaultHasher, Hash, Hasher};

pub(super) const CHOICE: u32 = 6;
pub(super) const RADIO: u32 = 7;
pub(super) const CHECK: u32 = 8;
pub(super) const SWITCH: u32 = 32;
pub(super) const CHIP: u32 = 33;
pub(super) const OPTION_CARD: u32 = 34;
pub(super) const SEPARATOR: u32 = 9;
pub(super) const TABLE: u32 = 10;
pub(super) const NOTEBOOK: u32 = 11;
pub(super) const PAGE: u32 = 12;
pub(super) const CHART: u32 = 13;
pub(super) const SLIDER: u32 = 14;
pub(super) const DATE: u32 = 15;
pub(super) const ACCORDION_PAGE: u32 = 16;
pub(super) const CODE: u32 = 17;

pub(super) const MULTILINE: u64 = 1;
pub(super) const VERTICAL_LINE: u64 = 2;
pub(super) const LINE_CHART: u64 = 4;
pub(super) const DISABLED: u64 = 8;
pub(super) const AREA_CHART: u64 = 16;
// A FormControl whose input requires a value: its label carries upstream's asterisk.
pub(super) const REQUIRED: u64 = 32;
pub(super) const HORIZONTAL_CHART: u64 = 64;
pub(super) const POLAR_CHART: u64 = 128;
pub(super) const DONUT_CHART: u64 = 256;
pub(super) const SEMICIRCULAR_CHART: u64 = 512;
pub(super) const RADIAL_CHART: u64 = 1024;
pub(super) const SINGLE_STACK_CHART: u64 = 2048;
pub(super) const RADAR_CHART: u64 = 4096;
pub(super) const SCATTER_CHART: u64 = 8192;
pub(super) const MARKDOWN_LABEL: u64 = 16384;
pub(super) const MEDIA_ICON: u64 = 32768;
pub(super) const MEDIA_HORIZONTAL: u64 = 65536;
pub(super) const ICON_BUTTON: u64 = 131072;
pub(super) const LIST_BLOCK: u64 = 262144;
pub(super) const LIST_IMAGE: u64 = 524288;
pub(super) const LIST_SMALL: u64 = 1048576;
pub(super) const LIST_ACTION: u64 = 2097152;
pub(super) const METRIC_INLINE: u64 = 4194304;
pub(super) const CARD_SNIPPET: u64 = 8388608;
pub(super) const CARD_CAROUSEL: u64 = 16777216;
pub(super) const CARD_FIXED: u64 = 33554432;
pub(super) const CARD_ACTION: u64 = 67108864;
pub(super) const CARD_TINT: u64 = 134217728;
pub(super) const CAROUSEL_PAGED: u64 = 268435456;
pub(super) const CAROUSEL_SLIDE: u64 = 536870912;
pub(super) const MODAL_OPEN: u64 = 1073741824;
pub(super) const PASSWORD: u64 = 2147483648;
pub(super) const SLIDER_DISCRETE: u64 = 1 << 32;
// A line or area chart carries its curve in `extent`: upstream's default monotone curve,
// straight segments, or steps halfway between points.
pub(super) const CURVE_NATURAL: i32 = 0;
pub(super) const CURVE_LINEAR: i32 = 1;
pub(super) const CURVE_STEP: i32 = 2;

const MAX_OPTIONS: usize = 128;
const MAX_COLUMNS: usize = 24;
pub(super) const MAX_TABLE_ROWS: usize = 1024;
const MAX_CATEGORIES: usize = 128;
const MAX_SERIES: usize = 12;
const MAX_GALLERY_IMAGES: usize = 16;
pub(super) const MAX_LIST_ITEMS: usize = 128;
pub(super) const MAX_CARD_ITEMS: usize = 32;

#[derive(Default)]
pub(super) struct Cell {
    pub text: String,
    pub number: Option<f64>,
}

impl Cell {
    pub(super) fn label(text: impl Into<String>) -> Self {
        Self {
            text: text.into(),
            number: None,
        }
    }
}

pub(super) struct Field {
    pub form: Option<String>,
    pub name: String,
    pub binding: Option<String>,
    pub rules: Vec<Rule>,
    pub component: &'static str,
    pub value: Value,
    pub default: Value,
    pub options: Vec<String>,
    pub disabled_options: HashSet<usize>,
    pub range: Option<SliderRange>,
}

pub(super) struct SliderRange {
    min: f64,
    max: f64,
    step: f64,
    steps: usize,
}

impl SliderRange {
    pub fn value(&self, tick: usize) -> Option<f64> {
        (tick <= self.steps).then(|| (self.min + self.step * tick as f64).min(self.max))
    }

    fn tick(&self, value: f64) -> usize {
        ((value.clamp(self.min, self.max) - self.min) / self.step)
            .round()
            .clamp(0.0, self.steps as f64) as usize
    }
}

impl Field {
    /// The key upstream's form validation keeps this field's error under: its form and name.
    pub fn error_key(&self) -> (Option<String>, String) {
        (self.form.clone(), self.name.clone())
    }

    /// Upstream's validateField: the message for `value`, if this field's rules reject it. A
    /// slider is checked by its first value, as upstream checks it.
    pub fn error_for(&self, value: &Value) -> Option<String> {
        let value = match value {
            Value::List(values) if self.range.is_some() => values.first().unwrap_or(&Value::Null),
            value => value,
        };
        rules::check(value, &self.rules)
    }

    fn new(
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        component: &'static str,
    ) -> Self {
        let name = prop(element, "name").to_owned();
        let binding = match element.props.get("value") {
            Some(Value::Bind(binding)) => Some(binding.clone()),
            _ => None,
        };
        let value = match binding.as_deref() {
            Some(binding) => runtime.store().get(binding).cloned().unwrap_or(Value::Null),
            None => runtime.field(form, &name),
        };
        let rules = element
            .props
            .get("rules")
            .map(rules::parse)
            .unwrap_or_default();
        Self {
            form: form.map(str::to_owned),
            name,
            binding,
            rules,
            component,
            value,
            default: Value::Null,
            options: Vec::new(),
            disabled_options: HashSet::new(),
            range: None,
        }
    }

    pub fn write(&self, runtime: &mut Runtime, value: Value) -> Vec<Effect> {
        match self.binding.as_deref() {
            Some(binding) => runtime.write(binding, value),
            None => runtime.set_field(self.form.as_deref(), self.component, &self.name, value),
        }
    }

    pub fn read(&self, runtime: &Runtime) -> Value {
        match self.binding.as_deref() {
            Some(binding) => runtime.store().get(binding).cloned().unwrap_or(Value::Null),
            None => runtime.field(self.form.as_deref(), &self.name),
        }
    }
}

pub(super) fn items<'a>(element: &'a Element, prop: &str) -> &'a [Value] {
    match element.props.get(prop) {
        Some(Value::List(items)) => items,
        _ => &[],
    }
}

pub(super) fn text_pair(title: &str, detail: &str) -> String {
    match (title.is_empty(), detail.is_empty()) {
        (false, false) => format!("{title}\n{detail}"),
        (false, true) => title.to_owned(),
        _ => detail.to_owned(),
    }
}

fn number(element: &Element, key: &str) -> Option<f64> {
    match element.props.get(key) {
        Some(Value::Num(value)) if value.is_finite() => Some(*value),
        _ => None,
    }
}

/// A card item's upstream context fields, by name, in their upstream insertion order.
type ItemContext<'a> = Vec<(&'a str, Option<serde_json::Value>)>;

/// The status tone a Callout, TextCallout or Tag variant asks for. TextCallout says "danger"
/// where Callout says "error"; both render the same tone.
pub(super) fn callout_tone(variant: &str) -> &'static str {
    match variant {
        "info" => "info",
        "warning" => "warning",
        "success" => "success",
        "error" | "danger" => "danger",
        _ => "neutral",
    }
}

/// Packs a Button's variant (bits 0-1), destructive type (bit 2) and size (bits 3-4).
/// Upstream buttons default to the primary variant and the medium size.
pub(super) fn button_style(element: &Element) -> i32 {
    let variant = match prop(element, "variant") {
        "secondary" => 1,
        "tertiary" => 2,
        _ => 0,
    };
    let destructive = i32::from(prop(element, "type") == "destructive");
    let size = match prop(element, "size") {
        "small" => 1,
        "extra-small" => 2,
        "large" => 3,
        _ => 0,
    };
    // IconButton's shape; Button has none.
    let circle = i32::from(prop(element, "shape") == "circle");
    variant | destructive << 2 | size << 3 | circle << 5
}

/// Tag and TagBlock sizes: 0 for sm, 1 for md, the default, and 2 for lg.
pub(super) fn tag_size(size: &str) -> i32 {
    match size {
        "sm" => 0,
        "lg" => 2,
        _ => 1,
    }
}

pub(super) fn icon_size(size: &str) -> i32 {
    match size {
        "xs" | "extra-small" => 16,
        "s" | "sm" | "small" => 20,
        "l" | "lg" | "large" => 32,
        "xl" => 40,
        _ => 24,
    }
}

fn label_value(value: &Value) -> String {
    match value {
        Value::Str(text) => text.clone(),
        Value::Null => String::new(),
        Value::Num(_) | Value::Bool(_) => value.to_json().to_string(),
        _ => String::new(),
    }
}

pub(super) const FLEX_LAYOUT: i32 = 1;

/// Packs the upstream Stack and Card flex parameters into `extent`, with the gap in `aux`:
/// bit 0 marks a flex container, bits 1-3 align, bits 4-6 justify, bits 7-8 the Card variant
/// and bit 9 wrap. Gaps use the upstream spacing tokens; a wrapping container gets its own key
/// because the native sizer type is chosen when it is created.
pub(super) fn flex_layout(element: &Element, node: &mut Node) {
    node.aux = match prop(element, "gap") {
        "none" => 0,
        "xs" => 6,
        "s" => 8,
        "l" => 18,
        "xl" => 24,
        "2xl" => 36,
        _ => 12,
    };
    let align = match prop(element, "align") {
        "start" => 1,
        "center" => 2,
        "end" => 3,
        "baseline" => 4,
        _ => 0,
    };
    let wrap = matches!(element.props.get("wrap"), Some(Value::Bool(true)));
    let justify = match prop(element, "justify") {
        "center" => 1,
        "end" => 2,
        "between" => 3,
        "around" => 4,
        "evenly" => 5,
        _ => 0,
    };
    // Upstream Stack falls back to start when a wrapping row asks for space-between.
    let justify = if wrap && justify == 3 && element.name == "Stack" {
        0
    } else {
        justify
    };
    let variant = if element.name == "Card" {
        match prop(element, "variant") {
            "sunk" => 2,
            "clear" => 3,
            _ => 1,
        }
    } else {
        0
    };
    node.extent = FLEX_LAYOUT | align << 1 | justify << 4 | variant << 7 | i32::from(wrap) << 9;
    if wrap {
        node.key.push_str(":wrap");
    }
}

/// Formats a number as JavaScript's `String(number)` does for the values tables carry.
fn js_number(number: f64) -> String {
    if number.fract() == 0.0 && number.abs() < 1e15 {
        format!("{}", number as i64)
    } else {
        format!("{number}")
    }
}

fn option_elements(element: &Element) -> impl Iterator<Item = &Element> {
    items(element, "items")
        .iter()
        .take(MAX_OPTIONS)
        .filter_map(|item| match item {
            Value::Element(item) => Some(item.as_ref()),
            _ => None,
        })
}

/// Projects a range value, `{from, to}` with ISO dates either of which may be
/// missing, as "FROM/TO". Returns None for any other shape.
fn date_range_text(value: &Value) -> Option<String> {
    let side = |key: &str, map: &Map| match map.get(key) {
        None | Some(Value::Null) => Some(String::new()),
        Some(Value::Str(date)) if is_iso_date(date) => Some(date.clone()),
        _ => None,
    };
    match value {
        Value::Null => Some(String::new()),
        Value::Map(map) if map.keys().all(|key| key == "from" || key == "to") => {
            Some(format!("{}/{}", side("from", map)?, side("to", map)?))
        }
        _ => None,
    }
}

/// Reads a range edit, "FROM/TO", as upstream's `{from, to}` value with ISO dates.
/// The earlier date becomes `from`, and a range with neither date is empty.
pub(super) fn date_range_value(text: &str) -> Value {
    let (from, to) = text.split_once('/').unwrap_or((text, ""));
    let date = |side: &str| is_iso_date(side).then(|| side.to_owned());
    let (mut from, mut to) = (date(from), date(to));
    if let (Some(start), Some(end)) = (&from, &to)
        && start > end
    {
        std::mem::swap(&mut from, &mut to);
    }
    if from.is_none() && to.is_none() {
        return Value::Null;
    }
    let side = |date: Option<String>| date.map_or(Value::Null, Value::Str);
    Value::Map(Map::from_iter([
        ("from".to_owned(), side(from)),
        ("to".to_owned(), side(to)),
    ]))
}

pub(super) fn is_iso_date(date: &str) -> bool {
    let bytes = date.as_bytes();
    if bytes.len() != 10
        || bytes[4] != b'-'
        || bytes[7] != b'-'
        || !bytes
            .iter()
            .enumerate()
            .all(|(i, byte)| matches!(i, 4 | 7) || byte.is_ascii_digit())
    {
        return false;
    }
    let year = date[..4].parse::<u32>().unwrap_or(0);
    let month = date[5..7].parse::<usize>().unwrap_or(0);
    let day = date[8..].parse::<u32>().unwrap_or(0);
    let days = [
        31,
        if year % 4 == 0 && (year % 100 != 0 || year % 400 == 0) {
            29
        } else {
            28
        },
        31,
        30,
        31,
        30,
        31,
        31,
        30,
        31,
        30,
        31,
    ];
    year > 0 && month > 0 && month <= days.len() && day > 0 && day <= days[month - 1]
}

impl Snapshot {
    pub(super) fn text_field(
        &mut self,
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        node: &mut Node,
    ) {
        let multiline = element.name == "TextArea";
        let mut field = Field::new(
            element,
            form,
            runtime,
            if multiline { "textarea" } else { "input" },
        );
        let input_type = prop(element, "type");
        let rule = if input_type == "number" {
            "numeric"
        } else {
            input_type
        };
        if matches!(rule, "numeric" | "email" | "url")
            && !field.rules.iter().any(|r| r.kind == rule)
        {
            field.rules.push(Rule {
                kind: rule.to_owned(),
                arg: None,
            });
        }
        node.kind = INPUT;
        node.key.push_str(":editable");
        if input_type == "password" {
            // Native password masking is fixed when the control is created, so a type change
            // replaces the control.
            node.flags |= PASSWORD;
            node.key.push_str(":password");
        }
        node.text = field.value.as_str().unwrap_or("").to_owned();
        node.hint = prop(element, "placeholder").to_owned();
        if multiline {
            node.flags |= MULTILINE;
            node.aux = number(element, "rows").unwrap_or(3.0).clamp(1.0, 20.0) as i32;
        }

        node.interaction = Interaction::Field(Box::new(field));
    }

    pub(super) fn choice(
        &mut self,
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        node: &mut Node,
    ) {
        let radio = element.name == "RadioGroup";
        let component = if radio { "radio-group" } else { "select" };
        let mut field = Field::new(element, form, runtime, component);
        let mut seen = HashSet::new();
        let mut fingerprint = DefaultHasher::new();
        for item in option_elements(element) {
            let value = prop(item, "value");
            if !seen.insert(value) {
                self.diagnostics
                    .push(("duplicate-option", node.statement.clone()));
                continue;
            }
            let label = prop(item, "label");
            let description = prop(item, "description");
            let disabled = matches!(item.props.get("disabled"), Some(Value::Bool(true)));
            value.hash(&mut fingerprint);
            label.hash(&mut fingerprint);
            description.hash(&mut fingerprint);
            disabled.hash(&mut fingerprint);
            if disabled {
                field.disabled_options.insert(field.options.len());
            }
            field.options.push(value.to_owned());
            // A radio item shows its description beneath its label, so it travels apart.
            let mut row = vec![Cell {
                text: label.to_owned(),
                number: disabled.then_some(1.0),
            }];
            if radio {
                row.push(Cell::label(description));
            }
            node.data.push(row);
        }
        if items(element, "items").len() > MAX_OPTIONS {
            self.diagnostics
                .push(("option-limit", node.statement.clone()));
        }
        let default = prop(element, "defaultValue");
        if radio
            && element.props.contains_key("defaultValue")
            && field.options.iter().any(|option| option == default)
        {
            field.default = Value::Str(default.to_owned());
        }
        if field.value.is_null() {
            field.value = field.default.clone();
        }
        node.aux = field
            .value
            .as_str()
            .and_then(|selected| field.options.iter().position(|option| option == selected))
            .map_or(-1, |index| index as i32);
        node.kind = if radio { RADIO } else { CHOICE };
        if radio {
            // A changed choice set is a new group, as upstream remounts its radio items.
            node.key
                .push_str(&format!(":{:016x}", fingerprint.finish()));
        }
        node.text = field.name.clone();
        node.hint = prop(element, "placeholder").to_owned();
        node.interaction = Interaction::Field(Box::new(field));
    }

    /// Projects CheckBoxGroup, SwitchGroup, Chips and OptionCards as a group node that owns the
    /// field, with one native toggle per item. Chips and OptionCards hold a list of values, or
    /// one value when their type is single; the other groups hold a map of item names to bools.
    pub(super) fn toggles(
        &mut self,
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        mut node: Node,
    ) -> Result<(), ()> {
        let (component, kind) = match element.name.as_str() {
            "SwitchGroup" => ("switch-group", SWITCH),
            "Chips" => ("chips", CHIP),
            "OptionCards" => ("option-cards", OPTION_CARD),
            _ => ("checkbox-group", CHECK),
        };
        let mode = match element.name.as_str() {
            "Chips" | "OptionCards" if prop(element, "type") == "multiple" => ToggleMode::Many,
            "Chips" | "OptionCards" => ToggleMode::One,
            _ => ToggleMode::Checks,
        };
        let mut field = Field::new(element, form, runtime, component);
        let value_defaults: HashSet<&str> = match element.props.get("defaultValue") {
            Some(Value::Str(value)) => HashSet::from([value.as_str()]),
            Some(Value::List(values)) if mode == ToggleMode::Many => {
                values.iter().filter_map(Value::as_str).collect()
            }
            _ => HashSet::new(),
        };
        let selected: Option<HashSet<&str>> = match (&field.value, mode) {
            (Value::List(values), ToggleMode::Many) => {
                Some(values.iter().filter_map(Value::as_str).collect())
            }
            (Value::Str(value), ToggleMode::One) => Some(HashSet::from([value.as_str()])),
            _ => None,
        };
        let mut checks = match &field.value {
            Value::Map(values) => values.clone(),
            _ => Map::new(),
        };
        let mut defaults = Map::new();
        let mut children = Vec::new();
        let parent = self.nodes.len();
        for item in option_elements(element) {
            let name = prop(
                item,
                if mode == ToggleMode::Checks {
                    "name"
                } else {
                    "value"
                },
            );
            if defaults.contains_key(name) {
                self.diagnostics
                    .push(("duplicate-option", node.statement.clone()));
                continue;
            }
            let default = if mode == ToggleMode::Checks {
                matches!(item.props.get("defaultChecked"), Some(Value::Bool(true)))
            } else {
                value_defaults.contains(name)
            };
            defaults.insert(name.to_owned(), Value::Bool(default));
            let checked = if mode == ToggleMode::Checks {
                matches!(
                    checks
                        .entry(name.to_owned())
                        .or_insert(Value::Bool(default)),
                    Value::Bool(true)
                )
            } else {
                selected
                    .as_ref()
                    .map_or(default, |selected| selected.contains(name))
            };
            let (label, hint) = if item.name == "OptionCard" {
                (prop(item, "title"), prop(item, "subtitle"))
            } else {
                (prop(item, "label"), prop(item, "description"))
            };
            let statement = item.statement.clone().unwrap_or_default();
            let data = match kind {
                CHIP => self.toggle_icon(item, "icon", &statement),
                OPTION_CARD => self.toggle_icon(item, "topContent", &statement),
                _ => Vec::new(),
            };
            children.push(Node {
                parent,
                kind,
                key: format!("{}/toggle:{}:{name}", node.key, name.len()),
                statement,
                component: item.name.clone(),
                text: if label.is_empty() {
                    name.to_owned()
                } else {
                    label.to_owned()
                },
                hint: hint.to_owned(),
                flags: if matches!(item.props.get("disabled"), Some(Value::Bool(true))) {
                    DISABLED
                } else {
                    0
                },
                aux: i32::from(checked),
                data,
                interaction: Interaction::Toggle {
                    name: name.to_owned(),
                    mode,
                },
                ..Node::default()
            });
        }
        if items(element, "items").len() > MAX_OPTIONS {
            self.diagnostics
                .push(("option-limit", node.statement.clone()));
        }
        if self.room(node.parent) < 1 + children.len() {
            return Err(());
        }
        if mode == ToggleMode::One {
            // One item at most stays chosen, as in a radio group.
            if let Some(first) = children.iter().position(|child| child.aux != 0) {
                for child in &mut children[first + 1..] {
                    child.aux = 0;
                }
            }
        }
        let chosen: Vec<Value> = children
            .iter()
            .filter(|child| child.aux != 0)
            .filter_map(|child| match &child.interaction {
                Interaction::Toggle { name, .. } => Some(Value::Str(name.clone())),
                _ => None,
            })
            .collect();
        let mut default_names = defaults
            .iter()
            .filter(|(_, value)| matches!(value, Value::Bool(true)))
            .map(|(name, _)| Value::Str(name.clone()));
        // Validate only the options that are currently displayed, retaining
        // other map entries in the runtime when a known option is toggled.
        match mode {
            ToggleMode::Many => {
                field.default = Value::List(default_names.collect());
                field.value = Value::List(chosen);
            }
            ToggleMode::One => {
                field.default = default_names.next().unwrap_or(Value::Null);
                field.value = chosen.into_iter().next().unwrap_or(Value::Null);
            }
            ToggleMode::Checks => {
                field.value = Value::Map(
                    defaults
                        .keys()
                        .map(|name| (name.clone(), checks[name].clone()))
                        .collect(),
                );
                field.default = Value::Map(defaults);
            }
        }
        if kind == SWITCH {
            // Upstream's SwitchGroup surfaces: card and sunk, or none when clear.
            let variant = match prop(element, "variant") {
                "card" => 1,
                "sunk" => 2,
                _ => 0,
            };
            node.kind = STACK;
            node.aux = 8;
            node.extent = FLEX_LAYOUT | variant << 7;
        } else if kind == CHIP || kind == OPTION_CARD {
            // A wrapping row: chips centred on a line, cards stretched to a row's height.
            let align = if kind == CHIP { 2 } else { 0 };
            node.kind = ROW;
            node.aux = if kind == CHIP { 8 } else { 12 };
            node.extent = FLEX_LAYOUT | align << 1 | 1 << 9;
            node.key.push_str(":wrap");
        } else {
            node.kind = STACK;
        }
        node.interaction = Interaction::Field(Box::new(field));
        self.add(node);
        for child in children {
            self.add(child);
        }
        Ok(())
    }

    /// The one row a chip or option card carries for its art: an Icon as
    /// ["icon", name, category], or an Image as ["image", src, alt].
    fn toggle_icon(&mut self, item: &Element, key: &str, statement: &str) -> Vec<Vec<Cell>> {
        let Some(Value::Element(art)) = item.props.get(key) else {
            return Vec::new();
        };
        let (tag, first, second) = match art.name.as_str() {
            "Icon" => ("icon", prop(art, "name"), prop(art, "category")),
            "Image" => ("image", prop(art, "src"), prop(art, "alt")),
            _ => return Vec::new(),
        };
        let first = self.media_source(first, statement);
        let second = if tag == "icon" {
            self.media_source(second, statement)
        } else {
            second.to_owned()
        };
        vec![vec![
            Cell::label(tag),
            Cell::label(first),
            Cell::label(second),
        ]]
    }

    pub(super) fn slider(
        &mut self,
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        node: &mut Node,
    ) -> bool {
        let (Some(min), Some(max)) = (number(element, "min"), number(element, "max")) else {
            return false;
        };
        let mut step = number(element, "step").unwrap_or(1.0);
        let discrete = prop(element, "variant") == "discrete";
        if !discrete {
            step = step.max(1.0);
        }
        let span = max - min;
        let steps = (span / step).floor();
        if !span.is_finite() || span <= 0.0 || step <= 0.0 || !(1.0..=4096.0).contains(&steps) {
            return false;
        }

        let mut field = Field::new(element, form, runtime, "slider");
        let range = SliderRange {
            min,
            max,
            step,
            steps: steps as usize,
        };
        let default = items(element, "defaultValue");
        let list = match &field.value {
            Value::List(values) => values.as_slice(),
            Value::Null => default,
            _ => return false,
        };
        // As upstream, a two-number value gives the slider two thumbs that select a range.
        let thumbs = list.len().max(1);
        if thumbs > 2 || default.len() > 2 {
            return false;
        }
        let mut ticks = Vec::with_capacity(thumbs);
        for value in list {
            match value {
                Value::Num(value) if value.is_finite() => ticks.push(range.tick(*value)),
                _ => return false,
            }
        }
        if ticks.is_empty() {
            ticks.push(0);
        }
        ticks.sort_unstable();
        let mut default_ticks: Vec<usize> = default
            .iter()
            .map(|value| match value {
                Value::Num(value) if value.is_finite() => range.tick(*value),
                _ => 0,
            })
            .collect();
        default_ticks.sort_unstable();
        if default_ticks.len() != thumbs {
            default_ticks = if thumbs == 2 {
                vec![0, range.steps]
            } else {
                vec![0]
            };
        }
        let values = |ticks: &[usize]| {
            ticks
                .iter()
                .map(|tick| range.value(*tick).unwrap_or(min))
                .collect::<Vec<_>>()
        };
        let display = values(&ticks);
        field.default = Value::List(values(&default_ticks).into_iter().map(Value::Num).collect());
        field.value = Value::List(display.iter().copied().map(Value::Num).collect());
        node.kind = if thumbs == 2 { SLIDER_RANGE } else { SLIDER };
        // As upstream, only the discrete variant marks its steps.
        if discrete {
            node.flags |= SLIDER_DISCRETE;
        }
        node.key
            .push_str(if thumbs == 2 { ":range" } else { ":single" });
        node.aux = ticks[0] as i32;
        node.upper = ticks[thumbs - 1] as i32;
        node.extent = range.steps as i32;
        let label = prop(element, "label");
        node.text = if label.is_empty() {
            field.name.clone()
        } else {
            label.to_owned()
        };
        // The slider's own label, if it has one, names it before its FormControl's label does.
        node.data.push(vec![Cell::label(label)]);
        node.hint = display
            .iter()
            .map(|value| label_value(&Value::Num(*value)))
            .collect::<Vec<_>>()
            .join(" \u{2013} ");
        field.range = Some(range);
        node.interaction = Interaction::Field(Box::new(field));
        true
    }

    pub(super) fn date_picker(
        &mut self,
        element: &Element,
        form: Option<&str>,
        runtime: &Runtime,
        node: &mut Node,
    ) {
        let range = prop(element, "mode") == "range";
        let mut field = Field::new(element, form, runtime, "date-picker");
        let text = if range {
            date_range_text(&field.value)
        } else {
            match &field.value {
                Value::Null => Some(String::new()),
                Value::Str(value) if is_iso_date(value) => Some(value.clone()),
                _ => None,
            }
        };
        let text = text.unwrap_or_else(|| {
            self.diagnostics
                .push(("invalid-date-value", node.statement.clone()));
            field.value = Value::Null;
            String::new()
        });
        node.kind = if range { DATE_RANGE } else { DATE };
        node.key.push_str(if range { ":range" } else { ":single" });
        node.text = text;
        node.interaction = Interaction::Field(Box::new(field));
    }

    /// Projects a Table. Text and number cells become a native data view. When any cell is a
    /// component, such as an action column's Button or a Tag made with Each, the table becomes
    /// a grid of native controls, as upstream renders cell components in place; returns true
    /// so the caller projects the cells with `table_cells`.
    pub(super) fn table(&mut self, element: &Element, node: &mut Node) -> bool {
        node.kind = TABLE;
        let mut headers = Vec::new();
        let mut columns = Vec::new();
        for value in items(element, "columns").iter().take(MAX_COLUMNS) {
            let Value::Element(column) = value else {
                continue;
            };
            headers.push(Cell::label(prop(column, "label")));
            columns.push(items(column, "data"));
        }
        if columns
            .iter()
            .any(|column| column.iter().any(|cell| matches!(cell, Value::Element(_))))
        {
            node.kind = TABLE_GRID;
            node.key.push_str(":grid");
            node.aux = i32::try_from(headers.len()).unwrap_or(i32::MAX);
            return true;
        }
        let rows = columns.iter().map(|column| column.len()).max().unwrap_or(0);
        if items(element, "columns").len() > MAX_COLUMNS || rows > MAX_TABLE_ROWS {
            self.diagnostics
                .push(("table-size-limit", node.statement.clone()));
        }
        node.data.push(headers);
        for row in 0..rows.min(MAX_TABLE_ROWS) {
            node.data.push(
                columns
                    .iter()
                    .map(|column| {
                        Cell::label(column.get(row).map_or_else(String::new, label_value))
                    })
                    .collect(),
            );
        }
        false
    }

    /// Pushes a grid table's cells in row order: a bold header label per column, then each
    /// row's cells. A component cell is projected as itself; any other value, or a component
    /// that projects nothing, becomes a label, so every cell holds exactly one grid position.
    /// Rows stop at `MAX_TABLE_ROWS`, or at the last whole row the grid budget holds.
    pub(super) fn table_cells(
        &mut self,
        element: &Element,
        index: usize,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        let columns: Vec<_> = items(element, "columns")
            .iter()
            .take(MAX_COLUMNS)
            .filter_map(|value| match value {
                Value::Element(column) => Some((prop(column, "label"), items(column, "data"))),
                _ => None,
            })
            .collect();
        let rows = columns
            .iter()
            .map(|(_, data)| data.len())
            .max()
            .unwrap_or(0);
        let mut complete = rows <= MAX_TABLE_ROWS;
        if self.room(index) < columns.len() * 2 {
            complete = columns.is_empty();
        } else {
            for (column, (label, _)) in columns.iter().enumerate() {
                self.cell_label(index, &format!("header:{column}"), label.to_string(), true)?;
            }
            for row in 0..rows.min(MAX_TABLE_ROWS) {
                let mark = (self.nodes.len(), self.grid_nodes);
                if self.table_row(&columns, row, index, form, runtime).is_err() {
                    // A row is whole or absent, so the grid keeps its shape.
                    self.nodes.truncate(mark.0);
                    self.grid_nodes = mark.1;
                    complete = false;
                    break;
                }
            }
        }
        if !complete {
            self.diagnostics
                .push(("table-size-limit", self.nodes[index].statement.clone()));
        }
        Ok(())
    }

    fn table_row(
        &mut self,
        columns: &[(&str, &[Value])],
        row: usize,
        index: usize,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        for (column, (_, data)) in columns.iter().enumerate() {
            let occurrence = format!("{row}:{column}");
            let before = self.nodes.len();
            match data.get(row) {
                Some(Value::Element(cell)) => {
                    self.push(cell, index, "cell", &occurrence, form, runtime)?
                }
                other => {
                    let text = other.map_or_else(String::new, label_value);
                    self.cell_label(index, &occurrence, text, false)?;
                }
            }
            if self.nodes.len() == before {
                self.cell_label(index, &occurrence, String::new(), false)?;
            }
        }
        Ok(())
    }

    fn cell_label(
        &mut self,
        parent: usize,
        place: &str,
        text: String,
        bold: bool,
    ) -> Result<(), ()> {
        if self.room(parent) == 0 {
            return Err(());
        }
        let key = format!("{}/cell:Label:{place}", self.nodes[parent].key);
        self.add(Node {
            parent,
            kind: LABEL,
            key,
            component: "Label".to_owned(),
            text,
            bold,
            ..Node::default()
        });
        Ok(())
    }

    pub(super) fn card_block(&mut self, element: &Element, node: &mut Node) {
        node.kind = CARD_BLOCK;
        if element.name != "SnippetCardBlock" && prop(element, "layout") == "carousel" {
            node.flags |= CARD_CAROUSEL;
        }
        if matches!(element.props.get("responsive"), Some(Value::Bool(false))) {
            node.flags |= CARD_FIXED;
        }
        // Upstream's card blocks default their gap to space-m.
        node.aux = 12;
        if let Some(gap) = element.props.get("gap").filter(|value| !value.is_null()) {
            let pixels = match gap {
                Value::Num(value) => Some(*value),
                Value::Str(value) => match value.as_str() {
                    "none" => Some(0.0),
                    "xs" => Some(2.0),
                    "s" => Some(4.0),
                    "m" => Some(8.0),
                    "l" => Some(12.0),
                    "xl" => Some(16.0),
                    "2xl" => Some(24.0),
                    _ => value
                        .strip_suffix("px")
                        .and_then(|number| number.trim().parse::<f64>().ok()),
                },
                _ => None,
            };
            if let Some(value) = pixels.filter(|value| value.is_finite()) {
                node.aux = value.clamp(0.0, 32.0) as i32;
            } else {
                self.diagnostics
                    .push(("unsupported-card-gap", node.statement.clone()));
            }
        }
        if items(element, "items").len() > MAX_CARD_ITEMS {
            self.diagnostics
                .push(("card-size-limit", node.statement.clone()));
        }
        let (plan, unsupported) = match element.props.get("action") {
            Some(Value::Plan(plan)) => (Some(plan.clone()), false),
            None | Some(Value::Null) => (None, false),
            _ => (None, true),
        };
        node.interaction = Interaction::CardBlock { plan, unsupported };
    }

    fn nonempty(value: Option<&str>) -> Option<&str> {
        value.filter(|text| !text.is_empty())
    }

    pub(super) fn card_item_action(
        &mut self,
        element: &Element,
        index: usize,
        parent: usize,
        position: usize,
        form: Option<&str>,
    ) {
        let child = |slot: &str| match element.props.get(slot) {
            Some(Value::Element(component)) => Some(component.as_ref()),
            _ => None,
        };
        let string = |slot: &str, name: &str| {
            child(slot)
                .and_then(|component| component.props.get(name))
                .and_then(Value::as_str)
        };
        let own = |name: &str| element.props.get(name).and_then(Value::as_str);
        let id = own("id");
        // Upstream shows a snippet side's full text as a tooltip when it is cut short.
        let tooltip = (element.name == "SnippetCardItem").then(|| {
            ["lhs:title", "lhs:subtitle", "rhs:value", "rhs:subtext"]
                .into_iter()
                .map(|path| {
                    let (slot, name) = path.split_once(':').unwrap_or_default();
                    Cell::label(string(slot, name).unwrap_or(""))
                })
                .collect::<Vec<_>>()
        });
        let value = child("rhs").is_some();
        let text = |value: Option<&str>| value.map(serde_json::Value::from);
        // Each card type mirrors its upstream renderer: the action label and the
        // item context fields, in their upstream insertion order.
        let (label, kind, fields): (Option<&str>, &str, ItemContext<'_>) = match element
            .name
            .as_str()
        {
            "SnippetCardItem" => {
                let title = string("lhs", "title");
                (
                    title.or(id),
                    "Snippet",
                    vec![
                        ("itemTitle", text(title)),
                        ("itemSubtitle", text(string("lhs", "subtitle"))),
                        ("itemValue", text(string("rhs", "value"))),
                    ],
                )
            }
            "OverviewCardItem" => {
                let title = string("top", "title").or_else(|| string("top", "value"));
                (
                    title.or(id),
                    "Overview",
                    vec![
                        ("itemTitle", text(title)),
                        (
                            "itemSubtitle",
                            text(string("top", "subtitle").or_else(|| string("top", "subtext"))),
                        ),
                        ("itemMetricValue", text(string("bottom", "value"))),
                    ],
                )
            }
            "ContextCardItem" => {
                let title = match element.props.get("title") {
                    Some(Value::Str(title)) => title.as_str(),
                    Some(Value::Element(tag)) => prop(tag, "text"),
                    _ => "",
                };
                (
                    Self::nonempty(Some(title)).or(Self::nonempty(id)),
                    "Context",
                    vec![
                        ("itemTitle", text(Some(title))),
                        ("itemBody", text(own("body"))),
                        ("itemBgColor", text(own("bgColor"))),
                        ("itemBgImageSrc", text(own("bgImageSrc"))),
                        ("itemBgImageAlt", text(own("bgImageAlt"))),
                    ],
                )
            }
            "CompositeCardItem" => {
                let title = string("header", "title").or_else(|| string("header", "value"));
                let alt = string("header", "alt");
                let footer = match element.props.get("footer") {
                    Some(Value::Map(footer)) => Some(footer),
                    _ => None,
                };
                let footer_prop =
                    |slot: &str, name: &str| match footer.and_then(|footer| footer.get(slot)) {
                        Some(Value::Element(component)) => {
                            component.props.get(name).map(Value::to_json)
                        }
                        _ => None,
                    };
                (
                    Self::nonempty(title)
                        .or(Self::nonempty(alt))
                        .or(Self::nonempty(id)),
                    "Composite",
                    vec![
                        ("itemHeaderTitle", text(title)),
                        (
                            "itemHeaderSubtitle",
                            text(
                                string("header", "subtitle")
                                    .or_else(|| string("header", "subtext")),
                            ),
                        ),
                        ("itemHeaderAlt", text(alt)),
                        ("itemBodyCount", Some(items(element, "body").len().into())),
                        ("itemFooterPrice", footer_prop("price", "value")),
                        ("itemFooterButtonLabel", footer_prop("button", "label")),
                    ],
                )
            }
            _ => {
                let body = string("body", "value");
                let tag = string("tag", "text");
                (
                    Self::nonempty(body)
                        .or(Self::nonempty(tag))
                        .or(Self::nonempty(id)),
                    "Visual",
                    vec![
                        ("itemTag", text(tag)),
                        ("itemBody", text(body)),
                        ("itemBodySubtext", text(string("body", "subtext"))),
                        ("itemBgImageSrc", text(own("bgImageSrc"))),
                        ("itemBgImageAlt", text(own("bgImageAlt"))),
                    ],
                )
            }
        };
        let label = label
            .map(str::to_owned)
            .unwrap_or_else(|| format!("{kind} card {}", position + 1));
        let Interaction::CardBlock { plan, unsupported } = &self.nodes[parent].interaction else {
            return;
        };
        let mut plan = plan.clone();
        let unsupported = *unsupported;
        if let Some(plan) = &mut plan {
            // The upstream context is JSON in property insertion order without undefined fields.
            let mut context = vec![format!(r#""itemIndex":{position}"#)];
            if let Some(id) = id {
                context.push(format!(r#""itemId":{}"#, serde_json::Value::from(id)));
            }
            context.extend(
                fields
                    .into_iter()
                    .filter_map(|(name, value)| value.map(|value| format!(r#""{name}":{value}"#))),
            );
            let suffix = format!("Selected item: {{{}}}", context.join(","));
            for step in &mut plan.steps {
                if let Step::ToAssistant { context, .. } = step {
                    let text = match context.take() {
                        None | Some(Value::Null) => suffix.clone(),
                        Some(Value::Str(text)) => format!("{text}\n{suffix}"),
                        Some(value) => format!("{}\n{suffix}", value.to_json()),
                    };
                    *context = Some(Value::Str(text));
                }
            }
        }
        let node = &mut self.nodes[index];
        node.text = label;
        if let Some(tooltip) = tooltip {
            // A snippet without a value shows a chevron in its place when it is clickable.
            node.aux = i32::from(value);
            node.data.push(tooltip);
        }
        if plan.is_some() || unsupported {
            node.flags |= CARD_ACTION;
            node.interaction = Interaction::Button {
                form: form.map(str::to_owned),
                plan,
                unsupported,
            };
        }
    }

    fn push_card_part(&mut self, parent: usize, slot: &str, mut node: Node) -> Result<(), ()> {
        if self.room(parent) == 0 {
            return Err(());
        }
        // Parts carry no statement of their own, so host lookups by name still find the card.
        // An image keeps the card's statement for its resolution diagnostics.
        let owner = &self.nodes[parent];
        node.key = format!("{}/{slot}:{}:inline", owner.key, node.component);
        if node.kind == MEDIA {
            node.statement = owner.statement.clone();
        }
        node.parent = parent;
        self.add(node);
        Ok(())
    }

    /// Projects the card's background image and plain-string title ahead of its element slots.
    pub(super) fn card_item_prefix(&mut self, element: &Element, index: usize) -> Result<(), ()> {
        if matches!(element.name.as_str(), "ContextCardItem" | "VisualCardItem") {
            let source = prop(element, "bgImageSrc");
            if !source.is_empty() {
                // Upstream paints the image behind the whole card, so it rides on the card:
                // one row of its source and alt text.
                let statement = self.nodes[index].statement.clone();
                let source = self.media_source(source, &statement);
                let alt = prop(element, "bgImageAlt");
                self.nodes[index].data = vec![vec![Cell::label(source), Cell::label(alt)]];
            }
        }
        if element.name == "ContextCardItem" {
            let title = prop(element, "title");
            if !title.is_empty() {
                let node = Node {
                    kind: LABEL,
                    component: "Text".to_owned(),
                    text: title.to_owned(),
                    ..Node::default()
                };
                self.push_card_part(index, "title", node)?;
            }
        }
        Ok(())
    }

    /// Projects the context body and the composite footer after the card's element slots.
    pub(super) fn card_item_suffix(
        &mut self,
        element: &Element,
        index: usize,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        if element.name == "ContextCardItem" {
            let body = prop(element, "body");
            if !body.is_empty() {
                let statement = self.nodes[index].statement.clone();
                let node = Node {
                    kind: LABEL,
                    component: "Markdown".to_owned(),
                    text: self.bounded_markdown(body, &statement),
                    bold: true,
                    flags: MARKDOWN_LABEL,
                    ..Node::default()
                };
                self.push_card_part(index, "body", node)?;
            }
        }
        if element.name == "CompositeCardItem" {
            let Some(Value::Map(footer)) = element.props.get("footer") else {
                return Ok(());
            };
            let parts: Vec<_> = ["price", "button"]
                .into_iter()
                .filter_map(|slot| match footer.get(slot) {
                    Some(Value::Element(child)) => Some((slot, child.as_ref())),
                    _ => None,
                })
                .collect();
            if parts.is_empty() {
                return Ok(());
            }
            let row = self.nodes.len();
            self.push_card_part(
                index,
                "footer",
                // Upstream stacks the price over a full-width button.
                Node {
                    kind: STACK,
                    component: "Footer".to_owned(),
                    ..Node::default()
                },
            )?;
            for (slot, child) in parts {
                let occurrence = child.statement.as_deref().unwrap_or("inline");
                self.push(child, row, slot, occurrence, form, runtime)?;
            }
        }
        Ok(())
    }

    /// Resolves `open` like upstream useStateField: a binding reads the store, otherwise the
    /// form field named "open" overrides the literal. Returns whether the modal is open.
    pub(super) fn modal(
        &mut self,
        element: &Element,
        node: &mut Node,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> bool {
        node.kind = MODAL;
        node.text = prop(element, "title").to_owned();
        node.aux = match prop(element, "size") {
            "sm" => 400,
            "lg" => 720,
            _ => 560,
        };
        let binding = match element.props.get("open") {
            Some(Value::Bind(target)) => Some(target.clone()),
            _ => None,
        };
        let value = match binding.as_deref() {
            Some(binding) => runtime.store().get(binding).cloned().unwrap_or(Value::Null),
            None => match runtime.field(form, "open") {
                Value::Null => element.props.get("open").cloned().unwrap_or(Value::Null),
                value => value,
            },
        };
        let open = matches!(value, Value::Bool(true)) || value.as_str() == Some("true");
        if open {
            node.flags |= MODAL_OPEN;
        }
        node.interaction = Interaction::Field(Box::new(Field {
            form: form.map(str::to_owned),
            name: "open".to_owned(),
            binding,
            rules: Vec::new(),
            component: "Modal",
            value,
            default: Value::Null,
            options: Vec::new(),
            disabled_options: HashSet::new(),
            range: None,
        }));
        open
    }

    /// Projects an editable table as three metadata rows (headers with widths, cell types, and
    /// select options as unit-separated value/label pairs) followed by `[id, values...]` rows.
    /// The saved form field replaces the streamed data, as upstream's `existingValue || data`.
    pub(super) fn editable_table(&mut self, element: &Element, node: &mut Node, runtime: &Runtime) {
        node.kind = EDITABLE_TABLE;
        let name = prop(element, "name").to_owned();
        let columns: Vec<&Map> = items(element, "columns")
            .iter()
            .filter_map(|column| match column {
                Value::Map(column) => Some(column),
                _ => None,
            })
            .take(MAX_COLUMNS)
            .collect();
        let text = |map: &Map, key: &str| match map.get(key) {
            Some(Value::Str(text)) => text.clone(),
            _ => String::new(),
        };
        node.data.push(
            columns
                .iter()
                .map(|column| Cell {
                    text: text(column, "header"),
                    number: match column.get("width") {
                        Some(Value::Num(width)) if *width > 0.0 => Some(*width),
                        _ => None,
                    },
                })
                .collect(),
        );
        node.data.push(
            columns
                .iter()
                .map(|column| Cell::label(text(column, "type")))
                .collect(),
        );
        node.data.push(
            columns
                .iter()
                .map(|column| {
                    let options = match column.get("options") {
                        Some(Value::List(options)) => options.as_slice(),
                        _ => &[],
                    };
                    Cell::label(
                        options
                            .iter()
                            .take(MAX_OPTIONS)
                            .filter_map(|option| match option {
                                Value::Map(option) => Some(format!(
                                    "{}\u{1f}{}",
                                    text(option, "value"),
                                    text(option, "label")
                                )),
                                _ => None,
                            })
                            .collect::<Vec<_>>()
                            .join("\u{1e}"),
                    )
                })
                .collect(),
        );
        let saved = runtime.field(Some(&name), &name);
        let rows = match &saved {
            Value::List(rows) => rows.as_slice(),
            _ => items(element, "data"),
        };
        if items(element, "columns").len() > MAX_COLUMNS || rows.len() > MAX_TABLE_ROWS {
            self.diagnostics
                .push(("table-size-limit", node.statement.clone()));
        }
        for row in rows.iter().take(MAX_TABLE_ROWS) {
            let Value::Map(row) = row else { continue };
            let values = match row.get("values") {
                Some(Value::List(values)) => values.as_slice(),
                _ => &[],
            };
            let mut cells = vec![Cell::label(label_value(
                row.get("id").unwrap_or(&Value::Null),
            ))];
            cells.extend((0..columns.len()).map(|index| match values.get(index) {
                Some(Value::Num(number)) => Cell {
                    text: js_number(*number),
                    number: Some(*number),
                },
                Some(value) => Cell::label(label_value(value)),
                None => Cell::label(""),
            }));
            node.data.push(cells);
        }
        node.text = name.clone();
        node.interaction = Interaction::Field(Box::new(Field {
            form: Some(name.clone()),
            name,
            binding: None,
            rules: Vec::new(),
            component: "EditableTable",
            value: saved,
            default: Value::Null,
            options: Vec::new(),
            disabled_options: HashSet::new(),
            range: None,
        }));
    }

    pub(super) fn carousel(&mut self, element: &Element, node: &mut Node) {
        node.kind = CARD_BLOCK;
        node.flags = CARD_CAROUSEL | CAROUSEL_PAGED;
        // Upstream's Carousel spaces its slides by space-m.
        node.aux = 12;
        if items(element, "children").len() > MAX_CARD_ITEMS {
            self.diagnostics
                .push(("card-size-limit", node.statement.clone()));
        }
    }

    /// Projects each inner children list as one positional slide, as upstream keys slides by index.
    pub(super) fn carousel_slides(
        &mut self,
        element: &Element,
        index: usize,
        form: Option<&str>,
        runtime: &Runtime,
    ) -> Result<(), ()> {
        let flags = CAROUSEL_SLIDE
            | if prop(element, "variant") == "sunk" {
                CARD_TINT
            } else {
                0
            };
        for (position, slide) in items(element, "children")
            .iter()
            .take(MAX_CARD_ITEMS)
            .enumerate()
        {
            let Value::List(children) = slide else {
                continue;
            };
            if self.room(index) == 0 {
                return Err(());
            }
            let slide_index = self.nodes.len();
            let key = format!(
                "{}/children:CarouselItem:inline:{position}",
                self.nodes[index].key
            );
            self.add(Node {
                parent: index,
                kind: CARD_ITEM,
                key,
                component: "CarouselItem".to_owned(),
                flags,
                ..Node::default()
            });
            let mut counts = HashMap::new();
            for (child_position, child) in children.iter().enumerate() {
                let Value::Element(child) = child else {
                    continue;
                };
                let occurrence = if let Some(statement) = child.statement.as_deref() {
                    let count = counts.entry(statement).or_insert(0);
                    let occurrence = format!("named:{statement}:{count}");
                    *count += 1;
                    occurrence
                } else {
                    format!("inline:{child_position}")
                };
                self.push(child, slide_index, "children", &occurrence, form, runtime)?;
            }
        }
        Ok(())
    }

    pub(super) fn entity_list(&mut self, element: &Element, node: &mut Node) {
        node.kind = ENTITY_LIST;
        let small = prop(element, "size") == "small";
        if small {
            node.flags |= LIST_SMALL;
        }
        let entry = |value: &Value, kind: &str| {
            let Value::Map(row) = value else { return None };
            let text = |name| row.get(name).and_then(Value::as_str).unwrap_or("");
            Some(vec![
                Cell::label(text("left")),
                Cell::label(text("right")),
                Cell::label(kind),
                Cell::label(text("rightVariant")),
            ])
        };
        if !small
            && let Some(header) = element
                .props
                .get("header")
                .and_then(|value| entry(value, "header"))
        {
            node.data.push(header);
        }
        let rows = items(element, "rows");
        if rows.len() > MAX_LIST_ITEMS {
            self.diagnostics
                .push(("list-size-limit", node.statement.clone()));
        }
        node.data.extend(
            rows.iter()
                .take(MAX_LIST_ITEMS)
                .filter_map(|value| entry(value, "body")),
        );
        if !small
            && let Some(footer) = element
                .props
                .get("footer")
                .and_then(|value| entry(value, "footer"))
        {
            node.data.push(footer);
        }
    }

    pub(super) fn list_item(&mut self, element: &Element, node: &mut Node, parent: usize) {
        node.kind = LIST_ITEM;
        node.flags |= self.nodes[parent].flags & (LIST_SMALL | LIST_IMAGE);
        node.text = prop(element, "title").to_owned();
        node.hint = prop(element, "subtitle").to_owned();
        let image = element.props.get("image");
        let (src, alt) = match image {
            Some(Value::Map(image)) if node.flags & LIST_IMAGE != 0 => {
                let text = |name| image.get(name).and_then(Value::as_str).unwrap_or("");
                (
                    self.media_source(text("src"), &node.statement),
                    text("alt").to_owned(),
                )
            }
            _ => (String::new(), String::new()),
        };
        node.data.push(vec![
            Cell::label(src),
            Cell::label(alt),
            Cell::label(prop(element, "actionLabel")),
        ]);
        let (plan, unsupported) = match element.props.get("action") {
            Some(Value::Plan(plan)) => (Some(plan.clone()), false),
            None | Some(Value::Null) => return,
            _ => (None, true),
        };
        node.flags |= LIST_ACTION;
        // The upstream list action is page-scoped and uses the item title.
        node.interaction = Interaction::Button {
            form: None,
            plan,
            unsupported,
        };
    }

    pub(super) fn metric(&mut self, element: &Element, node: &mut Node) {
        node.kind = METRIC;
        let inline = element.name == "MetricIndicatorInline";
        if inline {
            node.flags |= METRIC_INLINE;
        }
        node.text = prop(element, "value").to_owned();
        node.hint = prop(element, "subtext").to_owned();
        let mut direction = "";
        let mut trend = None;
        if let Some(Value::Map(value)) = element.props.get("trend") {
            direction = value.get("direction").and_then(Value::as_str).unwrap_or("");
            if matches!(direction, "up" | "down") {
                trend = match value.get("value") {
                    Some(Value::Num(value)) if value.is_finite() => Some(*value),
                    _ => None,
                };
                if trend.is_some_and(|value| value < 0.0) {
                    self.diagnostics
                        .push(("negative-metric-trend", node.statement.clone()));
                }
            }
            if trend.is_none() {
                self.diagnostics
                    .push(("invalid-metric-trend", node.statement.clone()));
            }
        }
        node.data.push(vec![
            Cell::label(if inline {
                ""
            } else {
                prop(element, "previousValue")
            }),
            Cell {
                text: direction.to_owned(),
                number: trend,
            },
        ]);
    }

    fn media_source(&mut self, value: &str, statement: &str) -> String {
        if value.len() > 2048 || value.contains('\0') {
            self.diagnostics
                .push(("media-source-limit", statement.to_owned()));
            String::new()
        } else {
            value.to_owned()
        }
    }

    pub(super) fn icon_props(&mut self, element: &Element, statement: &str) -> (String, String) {
        let icon = match element.props.get("icon") {
            Some(Value::Element(icon)) if icon.name == "Icon" => icon.as_ref(),
            _ => return (String::new(), String::new()),
        };
        (
            self.media_source(prop(icon, "name"), statement),
            self.media_source(prop(icon, "category"), statement),
        )
    }

    pub(super) fn media(&mut self, element: &Element, node: &mut Node) {
        node.kind = MEDIA;
        let icon = matches!(element.name.as_str(), "Icon" | "IconText");
        if icon {
            node.flags |= MEDIA_ICON;
            if element.name == "Icon" {
                node.text = self.media_source(prop(element, "name"), &node.statement);
                node.hint = self.media_source(prop(element, "category"), &node.statement);
                node.aux = 24;
                node.extent = node.aux;
            } else {
                (node.text, node.hint) = self.icon_props(element, &node.statement);
                // Upstream's IconText always draws its icon in a large IconTag: a 16 pixel
                // icon on a 36 pixel badge, whatever its iconSize.
                node.aux = 16;
                node.extent = 36;
            }
        } else {
            node.text = self.media_source(prop(element, "src"), &node.statement);
            node.hint = prop(element, "alt").to_owned();
            (node.aux, node.extent) = match element.name.as_str() {
                "ImageText" => {
                    let size = number(element, "imageSize")
                        .unwrap_or(40.0)
                        .clamp(16.0, 160.0) as i32;
                    (size, size)
                }
                "ImageBlock" | "ImageTextLarge" => (420, 260),
                _ => (160, 120),
            };
        }
        if matches!(element.name.as_str(), "ImageText" | "IconText")
            && prop(element, "layout") != "vertical"
        {
            node.flags |= MEDIA_HORIZONTAL;
        }
        if matches!(
            element.name.as_str(),
            "ImageText" | "ImageTextLarge" | "IconText"
        ) {
            node.bold = element.name == "ImageTextLarge"
                || matches!(element.props.get("bold"), Some(Value::Bool(true)));
            // Upstream draws filled and soft badges as neutral ones.
            let variant = match prop(element, "iconVariant") {
                variant @ ("info" | "success" | "warning" | "danger" | "inverted") => variant,
                _ => "neutral",
            };
            node.data.push(vec![
                Cell::label(prop(element, "title")),
                Cell::label(prop(element, "subtitle")),
                Cell::label(if icon { variant } else { "" }),
            ]);
        }
    }

    pub(super) fn gallery(&mut self, element: &Element, node: &mut Node) {
        node.kind = GALLERY;
        let images = items(element, "images");
        if images.len() > MAX_GALLERY_IMAGES {
            self.diagnostics
                .push(("gallery-size-limit", node.statement.clone()));
        }
        for value in images.iter().take(MAX_GALLERY_IMAGES) {
            let Value::Map(image) = value else { continue };
            let text = |key| image.get(key).and_then(Value::as_str).unwrap_or("");
            node.data.push(vec![
                Cell::label(self.media_source(text("src"), &node.statement)),
                Cell::label(text("alt")),
                Cell::label(text("details")),
            ]);
        }
    }

    pub(super) fn bounded_markdown(&mut self, source: &str, statement: &str) -> String {
        const MAX_BYTES: usize = 32 * 1024;
        const MAX_LINES: usize = 512;
        let normalized = source.replace("\r\n", "\n").replace('\r', "\n");
        let source = normalized.as_str();
        let mut end = source.len().min(MAX_BYTES);
        while !source.is_char_boundary(end) {
            end -= 1;
        }
        if let Some((index, _)) = source[..end].match_indices('\n').nth(MAX_LINES - 1) {
            end = index;
        }
        let mut text = source[..end].replace('\0', "\u{fffd}");
        if end < source.len() {
            self.diagnostics
                .push(("markdown-size-limit", statement.to_owned()));
            text.push_str("\n[Markdown display limit reached]");
        }
        text
    }

    pub(super) fn polar_chart(&mut self, element: &Element, node: &mut Node) {
        node.kind = CHART;
        node.flags = POLAR_CHART;
        node.aux = 260;
        if element.name == "RadialChart" {
            node.flags |= RADIAL_CHART;
        } else if element.name == "SingleStackedBarChart" {
            node.flags |= SINGLE_STACK_CHART;
            node.aux = 180;
        } else {
            match prop(element, "variant") {
                "" | "pie" => {}
                "donut" => node.flags |= DONUT_CHART,
                _ => {
                    self.diagnostics
                        .push(("unsupported-chart-variant", node.statement.clone()));
                    return;
                }
            }
            match prop(element, "appearance") {
                "" | "circular" => {}
                "semiCircular" => node.flags |= SEMICIRCULAR_CHART,
                _ => {
                    self.diagnostics
                        .push(("unsupported-chart-variant", node.statement.clone()));
                    return;
                }
            }
        }
        let labels = items(element, "labels");
        let values = items(element, "values");
        if labels.len() > MAX_CATEGORIES || values.len() > MAX_CATEGORIES {
            self.diagnostics
                .push(("chart-size-limit", node.statement.clone()));
        }
        let labels = labels.iter().take(MAX_CATEGORIES);
        let mut categories = Vec::new();
        let mut samples = vec![Cell::label("Value")];
        let mut negative = false;
        for (index, label) in labels.enumerate() {
            categories.push(Cell::label(label_value(label)));
            let number = match values.get(index) {
                Some(Value::Num(value)) if value.is_finite() => Some(*value),
                _ => None,
            };
            negative |= number.is_some_and(|value| value < 0.0);
            samples.push(Cell {
                text: String::new(),
                number,
            });
        }
        if negative {
            self.diagnostics
                .push(("negative-polar-chart-value", node.statement.clone()));
        }
        node.data.push(categories);
        node.data.push(samples);
    }

    pub(super) fn scatter_chart(&mut self, element: &Element, node: &mut Node) {
        node.kind = CHART;
        node.flags = SCATTER_CHART;
        node.aux = 300;
        node.text = prop(element, "xLabel").to_owned();
        node.hint = prop(element, "yLabel").to_owned();
        node.data.push(vec![
            Cell::label("Dataset"),
            Cell::label("X"),
            Cell::label("Y"),
            Cell::label("Z"),
        ]);
        let datasets = items(element, "datasets");
        let mut limited = datasets.len() > MAX_SERIES;
        for (index, value) in datasets.iter().take(MAX_SERIES).enumerate() {
            let Value::Element(dataset) = value else {
                continue;
            };
            let points = items(dataset, "points");
            limited |= points.len() > MAX_CATEGORIES;
            for value in points.iter().take(MAX_CATEGORIES) {
                if node.data.len() > MAX_TABLE_ROWS {
                    limited = true;
                    break;
                }
                let Value::Element(point) = value else {
                    continue;
                };
                let (Some(x), Some(y)) = (number(point, "x"), number(point, "y")) else {
                    continue;
                };
                // The header cell's number carries the dataset palette index; its
                // text remains the dataset name. The values grid strips the index.
                node.data.push(vec![
                    Cell {
                        text: prop(dataset, "name").to_owned(),
                        number: Some(index as f64),
                    },
                    Cell {
                        text: String::new(),
                        number: Some(x),
                    },
                    Cell {
                        text: String::new(),
                        number: Some(y),
                    },
                    Cell {
                        text: String::new(),
                        number: number(point, "z"),
                    },
                ]);
            }
        }
        if limited {
            self.diagnostics
                .push(("chart-size-limit", node.statement.clone()));
        }
    }

    pub(super) fn chart(&mut self, element: &Element, node: &mut Node) {
        node.kind = CHART;
        node.aux = number(element, "height")
            .unwrap_or(240.0)
            .clamp(140.0, 600.0) as i32;
        node.text = prop(element, "xLabel").to_owned();
        node.hint = prop(element, "yLabel").to_owned();
        let variant = prop(element, "variant");
        let line = matches!(element.name.as_str(), "LineChart" | "AreaChart");
        let radar = element.name == "RadarChart";
        if radar {
            node.flags |= RADAR_CHART;
            node.aux = 300;
        }
        if line {
            node.flags |= LINE_CHART;
            if element.name == "AreaChart" {
                node.flags |= AREA_CHART;
            }
            node.extent = match variant {
                "linear" => CURVE_LINEAR,
                "step" => CURVE_STEP,
                _ => CURVE_NATURAL,
            };
        }
        if element.name == "HorizontalBarChart" {
            node.flags |= HORIZONTAL_CHART;
        }
        let supported = if radar {
            variant.is_empty()
        } else if line {
            matches!(variant, "" | "natural" | "linear" | "step")
        } else {
            matches!(variant, "" | "grouped" | "stacked")
        };
        if !supported {
            self.diagnostics
                .push(("unsupported-chart-variant", node.statement.clone()));
            return;
        }
        let labels = items(element, "labels");
        let series = items(element, "series");
        if labels.len() > MAX_CATEGORIES || series.len() > MAX_SERIES {
            self.diagnostics
                .push(("chart-size-limit", node.statement.clone()));
        }
        node.data.push(
            labels
                .iter()
                .take(MAX_CATEGORIES)
                .map(|value| Cell::label(label_value(value)))
                .collect(),
        );
        let groups = match element.props.get("stackGroups") {
            Some(Value::Map(groups)) => Some(groups),
            _ => None,
        };
        let mut slots = HashMap::new();
        let mut next_slot = 0;
        for value in series.iter().take(MAX_SERIES) {
            let Value::Element(series) = value else {
                continue;
            };
            let category = prop(series, "category");
            let mut header = Cell::label(category);
            // Bar headers carry the projected slot index alongside the display name.
            // In grouped mode an unmapped series occupies its own slot.
            if !line && !radar {
                let slot = if variant == "stacked" {
                    0
                } else if let Some(group) = groups
                    .and_then(|map| map.get(category))
                    .and_then(Value::as_str)
                {
                    *slots.entry(group).or_insert_with(|| {
                        let slot = next_slot;
                        next_slot += 1;
                        slot
                    })
                } else {
                    let slot = next_slot;
                    next_slot += 1;
                    slot
                };
                header.number = Some(slot as f64);
            }
            let mut row = vec![header];
            for value in items(series, "values").iter().take(MAX_CATEGORIES) {
                row.push(Cell {
                    text: String::new(),
                    number: match value {
                        Value::Num(number) if number.is_finite() => Some(*number),
                        _ => None,
                    },
                });
            }
            node.data.push(row);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn card_items_use_ids_and_current_item_action_context() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([snippets, overviews])
snippets = SnippetCardBlock([SnippetCardItem("north", IconText(Icon("check"), null, null, "North", "Region"), BoldText("number", "$12")), SnippetCardItem("south", ImageText("asset:wide", "South", "South"), Text("number", "$21"))], "grid", false, @ToAssistant("Show report", "Existing"), 12)
overviews = OverviewCardBlock([OverviewCardItem("revenue", Text("text", "Revenue", "Current"), MetricIndicatorInline("$33")), OverviewCardItem("cost", Text("text", "Costs"))], "carousel", true, @ToAssistant("Open metric"), "6px")
"#, 2).unwrap();
        let snippet = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.key.ends_with("card:5:north"))
            .unwrap();
        assert_eq!(snippet.kind, CARD_ITEM);
        assert_eq!(snippet.flags, CARD_SNIPPET | CARD_ACTION);
        // The tooltip row holds each side's heading and content; aux says the value is there.
        let tooltip: Vec<_> = snippet.data[0]
            .iter()
            .map(|cell| cell.text.as_str())
            .collect();
        assert_eq!(tooltip, ["North", "Region", "$12", ""]);
        assert_eq!(snippet.aux, 1);
        let key = snippet.key.clone();
        let block = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "snippets")
            .unwrap();
        assert_eq!(block.kind, CARD_BLOCK);
        assert_eq!(block.flags, CARD_FIXED);
        assert_eq!(block.aux, 12);
        let overview = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "overviews")
            .unwrap();
        assert_eq!(overview.flags, CARD_CAROUSEL);
        assert_eq!(overview.aux, 6);
        let index = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.key == key)
            .unwrap();
        page.click(index).unwrap();
        assert_eq!(page.events[0].message, "Show report");
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Existing
Selected item: {"itemIndex":0,"itemId":"north","itemTitle":"North","itemSubtitle":"Region","itemValue":"$12"}"#
        );

        assert_eq!(page.apply_edit(r#"snippets = SnippetCardBlock([SnippetCardItem("south", ImageText("asset:wide", "South", "South"), Text("number", "$21")), SnippetCardItem("north", IconText(Icon("check"), null, null, "North"), BoldText("number", "$19"))], "grid", false, @ToAssistant("Show report"), 12)"#, 4096).unwrap(), EditOutcome::Applied);
        let index = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.key == key)
            .unwrap();
        page.click(index).unwrap();
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":1,"itemId":"north","itemTitle":"North","itemValue":"$19"}"#
        );
        let overview_index = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.key.ends_with("card:7:revenue"))
            .unwrap();
        page.click(overview_index).unwrap();
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":0,"itemId":"revenue","itemTitle":"Revenue","itemSubtitle":"Current","itemMetricValue":"$33"}"#
        );

        let mut duplicate = Session::new().unwrap();
        duplicate.ingest(r#"root = OverviewCardBlock([OverviewCardItem("same", Text("text", "First")), OverviewCardItem("same", Text("text", "Duplicate"))], "grid", true, null, "unsafe-css")"#, 2).unwrap();
        assert_eq!(
            duplicate
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.kind == CARD_ITEM)
                .count(),
            1
        );
        assert!(
            duplicate
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "duplicate-card-id")
        );
        assert!(
            duplicate
                .snapshot
                .diagnostics
                .contains(&("unsupported-card-gap", "root".to_owned()))
        );

        let items = (0..=MAX_CARD_ITEMS)
            .map(|i| format!(r#"OverviewCardItem("{i}", Text("text", "Item"))"#))
            .collect::<Vec<_>>()
            .join(",");
        let source = format!("root = OverviewCardBlock([{items}])");
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        assert_eq!(
            bounded
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.kind == CARD_ITEM)
                .count(),
            MAX_CARD_ITEMS
        );
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("card-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn context_composite_and_visual_cards_project_parts_and_upstream_context() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([contexts, composites, visuals])
contexts = ContextCardBlock([ContextCardItem("plan", "Plan", "**Ready** now", "gray"), ContextCardItem("risk", Tag("Risk"), "Low", "gray", "asset:sky", "Sky"), ContextCardItem(null, "", "Body only")], "carousel", true, @ToAssistant("Pick context"))
composites = CompositeCardBlock([CompositeCardItem("lamp", ImageText("asset:lamp", "Desk lamp", "Lamp", "Brass"), [Text("text", "Warm light"), TagBlock(["New", "Sale"])], {price: MetricIndicatorWithStrikethrough("$40", null, "$55"), button: Button("Buy", @ToAssistant("Buy lamp"))}), CompositeCardItem("chair", null, [], {price: BoldText("number", "$90")})], "grid", false, @ToAssistant("Pick product", "Shop"), 10)
visuals = VisualCardBlock([VisualCardItem(BoldText("number", "Lisbon", "Portugal"), "pt", "asset:lisbon", Tag("City"), "Tram"), VisualCardItem(BoldText("number", ""), null, null, Tag("Coast"))], "grid", true, @ToAssistant("Pick place"))
"#, 2).unwrap();
        fn find(page: &Session, suffix: &str) -> usize {
            page.snapshot
                .nodes
                .iter()
                .position(|node| node.key.ends_with(suffix))
                .unwrap()
        }
        macro_rules! nodes {
            () => {
                page.snapshot.nodes
            };
        }

        let contexts = &nodes!()[find(&page, "/children:ContextCardBlock:named:contexts:0")];
        assert_eq!((contexts.kind, contexts.flags), (CARD_BLOCK, CARD_CAROUSEL));
        let plan = find(&page, "card:4:plan");
        assert_eq!(nodes!()[plan].flags, CARD_TINT | CARD_ACTION);
        assert_eq!(
            nodes!()[find(&page, "card:4:plan/title:Text:inline")].text,
            "Plan"
        );
        let body = &nodes!()[find(&page, "card:4:plan/body:Markdown:inline")];
        assert_eq!(
            (body.kind, body.flags, body.bold, body.text.as_str()),
            (LABEL, MARKDOWN_LABEL, true, "**Ready** now")
        );
        // A background image replaces the tint and rides on the card as its source and alt.
        let risk = find(&page, "card:4:risk");
        assert_eq!(nodes!()[risk].flags, CARD_ACTION);
        fn picture(page: &Session, card: usize) -> Vec<String> {
            page.snapshot.nodes[card].data[0]
                .iter()
                .map(|cell| cell.text.clone())
                .collect()
        }
        assert_eq!(picture(&page, risk), ["asset:sky", "Sky"]);
        assert!(
            nodes!()[risk + 1].key.ends_with("/title:Tag:inline")
                && nodes!()[risk + 1].text == "Risk"
        );
        assert_eq!(
            nodes!()
                .iter()
                .filter(|node| node.kind == CARD_ITEM && node.text == "Context card 3")
                .count(),
            1
        );

        let lamp = find(&page, "card:4:lamp");
        assert_eq!(nodes!()[lamp].text, "Lamp");
        // Body text, tags and the footer button are compacted as upstream's composite cards.
        let warm = &nodes!()[find(&page, "card:4:lamp/body:Text:inline:0")];
        assert_eq!(warm.data[0][0].text, "xs");
        assert_eq!(
            nodes!()[find(&page, "card:4:lamp/body:TagBlock:inline:1")].extent,
            0
        );
        let footer = find(&page, "card:4:lamp/footer:Footer:inline");
        assert_eq!(nodes!()[footer].kind, STACK);
        let buy = nodes!()
            .iter()
            .position(|node| node.parent == footer && node.kind == BUTTON)
            .unwrap();
        assert_eq!(nodes!()[buy].aux >> 3 & 3, 1);
        assert!(
            nodes!()
                .iter()
                .any(|node| node.parent == footer && node.kind == METRIC)
        );
        assert_eq!(
            nodes!()[find(&page, "/children:CompositeCardBlock:named:composites:0")].aux,
            10
        );
        assert_eq!(
            nodes!()[find(&page, "/children:CompositeCardBlock:named:composites:0")].flags,
            CARD_FIXED
        );

        page.click(plan).unwrap();
        assert_eq!(
            (
                page.events[0].message.as_str(),
                nodes!()[plan].text.as_str()
            ),
            ("Pick context", "Plan")
        );
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":0,"itemId":"plan","itemTitle":"Plan","itemBody":"**Ready** now","itemBgColor":"gray"}"#
        );
        page.click(risk).unwrap();
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":1,"itemId":"risk","itemTitle":"Risk","itemBody":"Low","itemBgColor":"gray","itemBgImageSrc":"asset:sky","itemBgImageAlt":"Sky"}"#
        );

        page.click(lamp).unwrap();
        assert_eq!(page.events[0].message, "Pick product");
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Shop
Selected item: {"itemIndex":0,"itemId":"lamp","itemHeaderTitle":"Lamp","itemHeaderSubtitle":"Brass","itemHeaderAlt":"Desk lamp","itemBodyCount":2,"itemFooterPrice":"$40","itemFooterButtonLabel":"Buy"}"#
        );
        page.click(find(&page, "card:5:chair")).unwrap();
        assert_eq!(nodes!()[find(&page, "card:5:chair")].text, "chair");
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Shop
Selected item: {"itemIndex":1,"itemId":"chair","itemBodyCount":0,"itemFooterPrice":"$90"}"#
        );
        // The footer button keeps its own action.
        page.click(buy).unwrap();
        assert_eq!(page.events[0].message, "Buy lamp");

        let lisbon = find(&page, "card:2:pt");
        assert_eq!(picture(&page, lisbon), ["asset:lisbon", "Tram"]);
        assert!(
            nodes!()[lisbon + 1].key.ends_with("/tag:Tag:inline")
                && nodes!()[lisbon + 2].key.ends_with("/body:BoldText:inline")
        );
        page.click(lisbon).unwrap();
        assert_eq!(
            (
                page.events[0].message.as_str(),
                nodes!()[lisbon].text.as_str()
            ),
            ("Pick place", "Lisbon")
        );
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":0,"itemId":"pt","itemTag":"City","itemBody":"Lisbon","itemBodySubtext":"Portugal","itemBgImageSrc":"asset:lisbon","itemBgImageAlt":"Tram"}"#
        );
        let coast = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.kind == CARD_ITEM && node.text == "Coast")
            .unwrap();
        page.click(coast).unwrap();
        let context: String = serde_json::from_str(&page.events[0].context_json).unwrap();
        assert_eq!(
            context,
            r#"Selected item: {"itemIndex":1,"itemTag":"Coast","itemBody":""}"#
        );

        // Mismatched items are skipped, and snippet blocks stay grid-only.
        let mut mixed = Session::new().unwrap();
        mixed.ingest(r#"root = Stack([ContextCardBlock([VisualCardItem(BoldText("number", "X")), ContextCardItem("a", "A")]), SnippetCardBlock([SnippetCardItem("s", Text("text", "S"))], "carousel")])"#, 2).unwrap();
        assert_eq!(
            mixed
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.kind == CARD_ITEM)
                .count(),
            2
        );
        assert!(
            mixed
                .snapshot
                .nodes
                .iter()
                .all(|node| node.flags & CARD_CAROUSEL == 0)
        );
        // A snippet without a value says so, for the chevron that takes its place.
        let lone = mixed
            .snapshot
            .nodes
            .iter()
            .find(|node| node.kind == CARD_ITEM && node.flags & CARD_SNIPPET != 0)
            .unwrap();
        assert_eq!((lone.aux, lone.data[0][0].text.as_str()), (0, ""));
    }

    #[test]
    fn list_and_metric_projection_preserves_identity_and_actions() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([facts, list, metric, previous])
facts = EntityList([{left: "Revenue", right: "$12", rightVariant: "number"}], "default", {left: "Key", right: "Value"}, {left: "Total", right: "$12"})
list = ListBlock([first, second], "image", "small")
first = ListItem("First", "Note", {src: "asset:wide", alt: "Preview"}, "Read", @ToAssistant("Open first"))
second = ListItem("Second")
metric = MetricIndicatorInline("$12", "Today", {direction: "up", value: 5.5})
previous = MetricIndicatorWithStrikethrough("$10", "Offer", "$12", {direction: "down", value: -2})
"#, 2).unwrap();
        let index = |name| {
            page.snapshot
                .nodes
                .iter()
                .position(|node| node.statement == name)
                .unwrap()
        };
        let facts = &page.snapshot.nodes[index("facts")];
        assert_eq!(facts.kind, ENTITY_LIST);
        assert_eq!(facts.data.len(), 3);
        assert_eq!(facts.data[0][2].text, "header");
        assert_eq!(facts.data[1][3].text, "number");
        assert_eq!(facts.data[2][2].text, "footer");
        let first_index = index("first");
        let first = &page.snapshot.nodes[first_index];
        let first_key = first.key.clone();
        assert_eq!(first.kind, LIST_ITEM);
        assert_eq!(first.aux, 1);
        assert_eq!(first.flags, LIST_IMAGE | LIST_SMALL | LIST_ACTION);
        assert_eq!(first.data[0][0].text, "asset:wide");
        // Every item carries the list's count, and bit 0 says some item has a subtitle.
        assert_eq!(first.extent, (2 << 1) | 1);
        assert_eq!(page.snapshot.nodes[index("second")].extent, (2 << 1) | 1);
        assert_eq!(page.snapshot.nodes[index("second")].aux, 2);
        assert_eq!(
            page.snapshot.nodes[index("second")].flags,
            LIST_IMAGE | LIST_SMALL
        );
        let metric = &page.snapshot.nodes[index("metric")];
        assert_eq!(metric.kind, METRIC);
        assert_eq!(metric.flags, METRIC_INLINE);
        assert_eq!(metric.data[0][1].number, Some(5.5));
        let previous = &page.snapshot.nodes[index("previous")];
        assert_eq!(previous.data[0][0].text, "$12");
        assert_eq!(previous.data[0][1].number, Some(-2.0));
        assert!(
            page.snapshot
                .diagnostics
                .contains(&("negative-metric-trend", "previous".to_owned()))
        );
        page.click(first_index).unwrap();
        assert_eq!(page.events[0].message, "Open first");
        assert!(page.events[0].form_name.is_empty());
        assert_eq!(
            page.apply_edit(r#"list = ListBlock([second, first], "number")"#, 1024)
                .unwrap(),
            super::super::EditOutcome::Applied
        );
        let first = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "first")
            .unwrap();
        assert_eq!(first.key, first_key);
        assert_eq!(first.aux, 2);
        assert_eq!(first.flags, LIST_ACTION);
        let source = format!(
            "root = EntityList([{}], \"small\", {{left: \"Header\", right: \"Value\"}})",
            vec![r#"{left: "Key", right: "Value"}"#; MAX_LIST_ITEMS + 1].join(",")
        );
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        assert_eq!(bounded.snapshot.nodes[0].data.len(), MAX_LIST_ITEMS);
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("list-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn media_projection_and_icon_action() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([image, icon, thumb, gallery, send])
image = Image("Alt", "asset:approved")
icon = Icon("check", "status")
thumb = ImageText("asset:approved", "Thumb", "Title", "Subtitle", true, "horizontal", 48)
gallery = ImageGallery([{src: "asset:approved", alt: "First", details: "Details"}, {src: "https://example.invalid/private"}])
send = IconButton("Send", Icon("arrow-right"), @ToAssistant("Send report"), null, "large")
"#, 2).unwrap();
        let index = |name| {
            page.snapshot
                .nodes
                .iter()
                .position(|node| node.statement == name)
                .unwrap()
        };
        let image = &page.snapshot.nodes[index("image")];
        assert_eq!(image.kind, MEDIA);
        assert_eq!(image.text, "asset:approved");
        assert_eq!(image.hint, "Alt");
        let icon = &page.snapshot.nodes[index("icon")];
        assert_eq!(icon.flags, MEDIA_ICON);
        assert_eq!(icon.text, "check");
        let thumb = &page.snapshot.nodes[index("thumb")];
        assert_eq!(thumb.flags, MEDIA_HORIZONTAL);
        assert_eq!(thumb.aux, 48);
        assert_eq!(thumb.data[0][0].text, "Title");
        assert!(thumb.bold);
        let gallery = &page.snapshot.nodes[index("gallery")];
        assert_eq!(gallery.kind, GALLERY);
        assert_eq!(gallery.data[0][2].text, "Details");
        assert_eq!(gallery.data.len(), 2);
        let send_index = index("send");
        assert_eq!(page.snapshot.nodes[send_index].flags, ICON_BUTTON);
        assert_eq!(
            page.snapshot.nodes[send_index].data[0][0].text,
            "arrow-right"
        );
        assert_eq!(
            page.snapshot.nodes[send_index].data[0][2].number,
            Some(32.0)
        );
        page.click(send_index).unwrap();
        assert_eq!(page.events[0].message, "Send report");

        let source = format!(
            "root = ImageGallery([{}])",
            vec![r#"{src: "asset:one"}"#; MAX_GALLERY_IMAGES + 1].join(",")
        );
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        assert_eq!(bounded.snapshot.nodes[0].data.len(), MAX_GALLERY_IMAGES);
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("gallery-size-limit", "root".to_owned()))
        );
        let source = format!("root = Image(\"Alt\", \"{}\")", "a".repeat(2049));
        bounded.ingest(&source, 2).unwrap();
        assert!(bounded.snapshot.nodes[0].text.is_empty());
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("media-source-limit", "root".to_owned()))
        );
    }

    #[test]
    fn markdown_projects_source_and_bounds_unicode() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Stack([md, label])
md = MarkDownRenderer("**Café**", "sunk")
label = TextContent("*Hello*", "large-heavy")
"#,
            2,
        )
        .unwrap();
        let md = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "md")
            .unwrap();
        assert_eq!(md.kind, MARKDOWN);
        assert_eq!(md.text, "**Café**");
        assert_eq!(md.hint, "sunk");
        let label = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "label")
            .unwrap();
        assert_eq!(label.flags, MARKDOWN_LABEL);
        assert!(label.bold);
        assert_eq!(label.hint, "large-heavy");

        let source = format!("root = MarkDownRenderer(\"{}\")", "🙂".repeat(8193));
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        let md = &bounded.snapshot.nodes[0];
        assert_eq!(md.text.chars().filter(|ch| *ch == '🙂').count(), 8192);
        assert!(md.text.ends_with("[Markdown display limit reached]"));
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("markdown-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn scatter_radar_and_single_stack_projection() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([scatter, radar, stack])
scatter = ScatterChart([ScatterSeries("A", [Point(-3, 4, 5), Point(2, 0), Point(null, 1), Point(1, 2, -4)]), ScatterSeries("B", [Point(0, -6)])], "Time", "Score")
radar = RadarChart(["A", "B", "C"], [Series("One", [-1, null, 5]), Series("Two", [2, 3, 4])])
stack = SingleStackedBarChart(["A", "B", "C"], [4, 0, null])
"#, 2).unwrap();
        let chart = |name| {
            page.snapshot
                .nodes
                .iter()
                .find(|node| node.statement == name)
                .unwrap()
        };
        let scatter = chart("scatter");
        assert_eq!(scatter.flags, SCATTER_CHART);
        assert_eq!(scatter.data.len(), 5);
        assert_eq!(scatter.data[1][0].text, "A");
        assert_eq!(scatter.data[1][1].number, Some(-3.0));
        assert_eq!(scatter.data[1][3].number, Some(5.0));
        assert_eq!(scatter.data[2][3].number, None);
        assert_eq!(scatter.data[3][3].number, Some(-4.0));
        assert_eq!(scatter.data[4][0].number, Some(1.0));
        let radar = chart("radar");
        assert_eq!(radar.flags, RADAR_CHART);
        assert_eq!(radar.data[1][1].number, Some(-1.0));
        assert_eq!(radar.data[1][2].number, None);
        assert_eq!(radar.data[1][0].number, None);
        assert_eq!(chart("stack").flags, POLAR_CHART | SINGLE_STACK_CHART);
        assert_eq!(chart("stack").data[1][2].number, Some(0.0));
        assert_eq!(chart("stack").data[1][3].number, None);

        let points = vec!["Point(1, 2)"; MAX_CATEGORIES + 1].join(",");
        let source = format!("root = ScatterChart([ScatterSeries(\"Wide\", [{points}])])");
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        assert_eq!(bounded.snapshot.nodes[0].data.len(), MAX_CATEGORIES + 1);
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("chart-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn modal_follows_its_binding_and_closing_writes_false() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Stack([edit, dialog, fixed, closed])
$show = false
edit = Button("Edit", Action([@Set($show, true)]))
dialog = Modal("Edit name", $show, [Input("name", "Name"), note], "sm")
note = TextContent("Inside")
fixed = Modal("Notice", true, [TextContent("Fixed")], "lg")
closed = Modal("Hidden", false, [TextContent("Never")])
"#,
            2,
        )
        .unwrap();
        let find = |page: &Session, name: &str| {
            page.snapshot
                .nodes
                .iter()
                .position(|node| node.statement == name)
                .unwrap()
        };
        let dialog = find(&page, "dialog");
        let node = &page.snapshot.nodes[dialog];
        assert_eq!(
            (node.kind, node.flags, node.aux, node.text.as_str()),
            (MODAL, 0, 400, "Edit name")
        );
        assert!(!page.snapshot.nodes.iter().any(|node| node.parent == dialog));
        let fixed = find(&page, "fixed");
        assert_eq!(
            (
                page.snapshot.nodes[fixed].flags,
                page.snapshot.nodes[fixed].aux
            ),
            (MODAL_OPEN, 720)
        );
        assert!(
            page.snapshot
                .nodes
                .iter()
                .any(|node| node.parent == fixed && node.text == "Fixed")
        );
        let closed = find(&page, "closed");
        assert_eq!(page.snapshot.nodes[closed].aux, 560);
        assert!(!page.snapshot.nodes.iter().any(|node| node.text == "Never"));

        page.click(find(&page, "edit")).unwrap();
        let dialog = find(&page, "dialog");
        assert_eq!(page.snapshot.nodes[dialog].flags, MODAL_OPEN);
        let children: Vec<_> = page
            .snapshot
            .nodes
            .iter()
            .filter(|node| node.parent == dialog)
            .collect();
        assert_eq!(children.len(), 2);
        assert_eq!(children[0].kind, INPUT);

        page.select(dialog, 0).unwrap();
        assert_eq!(page.runtime.store().get("$show"), Some(&Value::Bool(false)));
        let dialog = find(&page, "dialog");
        assert_eq!(page.snapshot.nodes[dialog].flags, 0);
        assert!(!page.snapshot.nodes.iter().any(|node| node.parent == dialog));

        // Without a binding, closing writes the "open" field, which then overrides the literal.
        let fixed = find(&page, "fixed");
        page.select(fixed, 0).unwrap();
        let fixed = find(&page, "fixed");
        assert_eq!(page.snapshot.nodes[fixed].flags, 0);
        assert!(!page.snapshot.nodes.iter().any(|node| node.text == "Fixed"));
        assert!(
            !page
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-component")
        );
    }

    #[test]
    fn workbench_prompt_examples_render_without_diagnostics() {
        // The Workbench sends the pinned upstream system prompt; everything it teaches by example
        // must project natively.
        let path = concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../../apps/workbench/fixtures/upstream-system-prompt.txt"
        );
        let prompt = std::fs::read_to_string(path).unwrap();
        let examples = &prompt
            [prompt.find("## Examples").unwrap()..prompt.find("## Important Rules").unwrap()];
        let programs: Vec<_> = examples
            .split("\nExample ")
            .skip(1)
            .map(|example| example.split_once(":\n\n").unwrap().1.trim())
            .collect();
        assert_eq!(programs.len(), 6);
        for program in programs {
            let mut page = Session::new().unwrap();
            page.ingest(program, 1).unwrap();
            assert!(
                page.snapshot.diagnostics.is_empty(),
                "{:?} in\n{program}",
                page.snapshot.diagnostics
            );
            assert!(page.snapshot.nodes.len() >= 3, "{program}");
        }
    }

    #[test]
    fn stack_and_card_project_upstream_flex_parameters() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Stack([plain, card, sunk, row, wrapped])
plain = Stack([TextContent("A")])
card = Card([TextContent("B")])
sunk = Card([TextContent("C")], "sunk", "row", "xl", "center", "between")
row = Stack([TextContent("D")], "row", "none", "end", "evenly")
wrapped = Stack([TextContent("E")], "row", "2xl", "baseline", "between", true)
"#,
            1,
        )
        .unwrap();
        let node = |name: &str| {
            page.snapshot
                .nodes
                .iter()
                .find(|node| node.statement == name)
                .unwrap()
        };
        assert_eq!(
            (node("plain").kind, node("plain").aux, node("plain").extent),
            (STACK, 12, FLEX_LAYOUT)
        );
        assert_eq!(
            (node("card").aux, node("card").extent),
            (12, FLEX_LAYOUT | 1 << 7)
        );
        assert_eq!(
            (node("sunk").kind, node("sunk").aux, node("sunk").extent),
            (ROW, 24, FLEX_LAYOUT | 2 << 1 | 3 << 4 | 2 << 7)
        );
        assert_eq!(
            (node("row").kind, node("row").aux, node("row").extent),
            (ROW, 0, FLEX_LAYOUT | 3 << 1 | 5 << 4)
        );
        let wrapped = node("wrapped");
        assert_eq!(
            (wrapped.aux, wrapped.extent),
            (36, FLEX_LAYOUT | 4 << 1 | 1 << 9)
        );
        assert!(wrapped.key.ends_with(":wrap"));
        assert!(!node("row").key.ends_with(":wrap"));
    }

    #[test]
    fn password_inputs_are_masked_validated_and_submitted_as_upstream() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Form("login", Buttons([Button("Sign in")]), [FormControl("Password", secret)])
secret = Input("secret", "Password", "password", {required: true, minLength: 8})
"#,
            1,
        )
        .unwrap();
        let find = |page: &Session, kind: u32| {
            page.snapshot
                .nodes
                .iter()
                .position(|node| node.kind == kind)
                .unwrap()
        };
        let secret = find(&page, INPUT);
        let key = page.snapshot.nodes[secret].key.clone();
        assert_eq!(page.snapshot.nodes[secret].flags & PASSWORD, PASSWORD);
        assert!(key.ends_with(":editable:password"), "{key}");
        page.input(secret, "short").unwrap();
        page.click(find(&page, BUTTON)).unwrap();
        assert!(page.events.is_empty());
        assert!(
            page.snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "invalid-form-field")
        );
        page.input(find(&page, INPUT), "long enough").unwrap();
        page.click(find(&page, BUTTON)).unwrap();
        assert_eq!(page.events.len(), 1);
        assert!(page.events[0].form_json.contains("long enough"));

        assert!(matches!(
            page.apply_edit(r#"secret = Input("secret", "Password", "text")"#, 1 << 20),
            Ok(EditOutcome::Applied)
        ));
        let text = find(&page, INPUT);
        assert_eq!(page.snapshot.nodes[text].flags & PASSWORD, 0);
        assert_ne!(page.snapshot.nodes[text].key, key);
        assert_eq!(page.snapshot.nodes[text].text, "long enough");
    }

    #[test]
    fn accessibility_facts_travel_with_their_nodes() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Stack([Separator(), Separator("horizontal", true), form])
form = Form("f", Buttons([Button("Save")]), [FormControl("Name", Input("name", "", "text", {required: true}), "As on your passport"), FormControl("Nick", Input("nick", "", "text", {required: false})), FormControl("Crust", RadioGroup("crust", [RadioItem("Thin", "Crispy", "thin"), RadioItem("Thick", "", "thick")])), FormControl("Price", Slider("price", "continuous", 0, 9, 1, [3], "Nightly price")), FormControl("Volume", Slider("vol", "continuous", 0, 9, 1, [3]))])
"#,
            1,
        )
        .unwrap();
        let nodes = &page.snapshot.nodes;
        let decorative: Vec<i32> = nodes
            .iter()
            .filter(|node| node.kind == SEPARATOR)
            .map(|node| node.aux)
            .collect();
        assert_eq!(decorative, [0, 1]);
        let control = |label: &str| nodes.iter().find(|node| node.text == label).unwrap();
        assert_eq!(control("Name").flags & REQUIRED, REQUIRED);
        assert_eq!(control("Name").hint, "As on your passport");
        assert_eq!(control("Nick").flags & REQUIRED, 0);
        assert_eq!(control("Crust").flags & REQUIRED, 0);
        let radio = nodes.iter().find(|node| node.kind == RADIO).unwrap();
        let cells: Vec<Vec<(&str, Option<f64>)>> = radio
            .data
            .iter()
            .map(|row| {
                row.iter()
                    .map(|cell| (cell.text.as_str(), cell.number))
                    .collect()
            })
            .collect();
        assert_eq!(
            cells,
            [
                vec![("Thin", None), ("Crispy", None)],
                vec![("Thick", None), ("", None)]
            ]
        );
        assert_eq!(radio.aux, -1);
        let own_labels: Vec<(&str, &str)> = nodes
            .iter()
            .filter(|node| node.kind == SLIDER)
            .map(|node| (node.text.as_str(), node.data[0][0].text.as_str()))
            .collect();
        assert_eq!(
            own_labels,
            [("Nightly price", "Nightly price"), ("vol", "")]
        );
    }

    #[test]
    fn editable_table_projects_typed_columns_and_saves_the_whole_table() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([sheet])
sheet = EditableTable("people", [{type: "text", key: "name", header: "Name", width: 160}, {type: "number", key: "age", header: "Age"}, {type: "select", key: "role", header: "Role", options: [{value: "dev", label: "Developer"}, {value: "pm", label: "Manager"}]}, {type: "date-single", key: "start", header: "Start"}, {type: "url", key: "site", header: "Site"}], [{id: "a", values: ["Ada", 36, "dev", "2026-01-05", "https://example.com"]}, {id: "b", values: ["Lin", 41.5]}])
"#, 2).unwrap();
        let sheet = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.statement == "sheet")
            .unwrap();
        let node = &page.snapshot.nodes[sheet];
        assert_eq!(
            (node.kind, node.text.as_str(), node.data.len()),
            (EDITABLE_TABLE, "people", 5)
        );
        let texts = |row: &[Cell]| row.iter().map(|cell| cell.text.clone()).collect::<Vec<_>>();
        assert_eq!(
            texts(&node.data[0]),
            ["Name", "Age", "Role", "Start", "Site"]
        );
        assert_eq!(
            (node.data[0][0].number, node.data[0][1].number),
            (Some(160.0), None)
        );
        assert_eq!(
            texts(&node.data[1]),
            ["text", "number", "select", "date-single", "url"]
        );
        assert_eq!(
            node.data[2][2].text,
            "dev\u{1f}Developer\u{1e}pm\u{1f}Manager"
        );
        assert_eq!(
            texts(&node.data[3]),
            ["a", "Ada", "36", "dev", "2026-01-05", "https://example.com"]
        );
        assert_eq!(
            (node.data[3][2].number, node.data[3][1].number),
            (Some(36.0), None)
        );
        assert_eq!(texts(&node.data[4]), ["b", "Lin", "41.5", "", "", ""]);
        assert!(
            !page
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-component")
        );

        assert!(page.input(sheet, "{}").is_err());
        page.input(
            sheet,
            r#"[{"id":"a","values":["Ada L",37,"pm","2026-02-01","https://example.org"]}]"#,
        )
        .unwrap();
        assert_eq!(page.events.len(), 1);
        assert_eq!(
            (
                page.events[0].action.as_str(),
                page.events[0].message.as_str(),
                page.events[0].form_name.as_str()
            ),
            ("continue_conversation", "Save Changes", "people")
        );
        let form: serde_json::Value = serde_json::from_str(&page.events[0].form_json).unwrap();
        assert!(form.to_string().contains("Ada L"), "{form}");
        let sheet = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.statement == "sheet")
            .unwrap();
        let node = &page.snapshot.nodes[sheet];
        assert_eq!(node.data.len(), 4);
        assert_eq!(
            texts(&node.data[3]),
            [
                "a",
                "Ada L",
                "37",
                "pm",
                "2026-02-01",
                "https://example.org"
            ]
        );
    }

    #[test]
    fn carousel_projects_positional_slides_with_nested_content() {
        let source = r#"root = Stack([gallery, Carousel([[TextContent("Solo")]], "sunk")])
gallery = Carousel([[TextContent("One"), note, note], [chart], []], "card")
note = TextContent("Note")
chart = PieChart(["A"], [1])
"#;
        let mut page = Session::new().unwrap();
        page.ingest(source, 2).unwrap();
        let nodes = &page.snapshot.nodes;
        let gallery = nodes
            .iter()
            .position(|node| node.statement == "gallery")
            .unwrap();
        assert_eq!(
            (
                nodes[gallery].kind,
                nodes[gallery].flags,
                nodes[gallery].aux
            ),
            (CARD_BLOCK, CARD_CAROUSEL | CAROUSEL_PAGED, 12)
        );
        let slides: Vec<usize> = (0..nodes.len())
            .filter(|&index| nodes[index].parent == gallery)
            .collect();
        assert_eq!(slides.len(), 3);
        for (position, &slide) in slides.iter().enumerate() {
            assert_eq!(
                (nodes[slide].kind, nodes[slide].flags),
                (CARD_ITEM, CAROUSEL_SLIDE)
            );
            assert_eq!(nodes[slide].component, "CarouselItem");
            assert!(
                nodes[slide]
                    .key
                    .ends_with(&format!("/children:CarouselItem:inline:{position}"))
            );
        }
        let contents = |slide: usize| {
            nodes
                .iter()
                .filter(|node| node.parent == slide)
                .map(|node| node.key.rsplit('/').next().unwrap().to_owned())
                .collect::<Vec<_>>()
        };
        assert_eq!(
            contents(slides[0]),
            [
                "children:TextContent:inline:0",
                "children:TextContent:named:note:0",
                "children:TextContent:named:note:1"
            ]
        );
        assert_eq!(contents(slides[1]), ["children:PieChart:named:chart:0"]);
        assert!(contents(slides[2]).is_empty());
        let sunk = nodes
            .iter()
            .find(|node| node.component == "CarouselItem" && node.parent != gallery)
            .unwrap();
        assert_eq!(sunk.flags, CAROUSEL_SLIDE | CARD_TINT);
        assert!(nodes.iter().any(|node| node.text == "Solo"));
        assert!(
            !page
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-component")
        );

        // A slide appended later leaves earlier slide keys unchanged.
        let mut longer = Session::new().unwrap();
        longer
            .ingest(
                &source.replace("[chart], []]", "[chart], [], [TextContent(\"Late\")]]"),
                2,
            )
            .unwrap();
        let keys = |session: &Session| {
            session
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.component == "CarouselItem")
                .map(|node| node.key.clone())
                .collect::<Vec<_>>()
        };
        assert_eq!(keys(&longer)[..3], keys(&page)[..3]);
        assert_eq!(keys(&longer).len(), keys(&page).len() + 1);

        let slides = vec![r#"[TextContent("x")]"#; MAX_CARD_ITEMS + 1].join(",");
        let mut bounded = Session::new().unwrap();
        bounded
            .ingest(&format!("root = Carousel([{slides}])"), 2)
            .unwrap();
        assert_eq!(
            bounded
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.component == "CarouselItem")
                .count(),
            MAX_CARD_ITEMS
        );
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("card-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn slices_render_nothing_and_validation_rejects_them_as_chart_labels() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([Slice("Alone", 4), pie, Card([Slice("Nested", 1), TextContent("Kept")])])
pie = PieChart([Slice("A", 2), Slice("B", 3)], [], "donut")
"#, 2).unwrap();
        // Upstream renders a placed Slice as nothing, and its validator drops Slice chart labels.
        assert!(
            page.snapshot
                .nodes
                .iter()
                .all(|node| node.component != "Slice")
        );
        assert_eq!(
            page.snapshot
                .nodes
                .iter()
                .filter(|node| node.parent == 0)
                .count(),
            2
        );
        assert_eq!(
            page.snapshot
                .diagnostics
                .iter()
                .filter(|(code, _)| *code == "slice-outside-chart")
                .count(),
            2
        );
        assert!(
            !page
                .snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "unsupported-component")
        );
        assert_eq!(
            page.snapshot
                .diagnostics
                .iter()
                .filter(|diagnostic| *diagnostic == &("type-mismatch", "pie".to_owned()))
                .count(),
            2
        );
        let pie = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.statement == "pie")
            .unwrap();
        assert_eq!((pie.kind, pie.data[0].len()), (CHART, 0));
        assert!(page.snapshot.nodes.iter().any(|node| node.text == "Kept"));
    }

    #[test]
    fn polar_charts_preserve_values_and_bound_projection() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"root = Stack([pie, donut, radial])
pie = PieChart(["A", "B", "C", "D"], [2, -3, null, 0])
donut = PieChart(["A", "B"], [5], "donut", "semiCircular")
radial = RadialChart(["A", "B"], [2, 8])
"#,
            2,
        )
        .unwrap();
        let chart = |name| {
            page.snapshot
                .nodes
                .iter()
                .find(|node| node.statement == name)
                .unwrap()
        };
        let pie = chart("pie");
        assert_eq!(pie.kind, CHART);
        assert_eq!(pie.flags, POLAR_CHART);
        assert_eq!(pie.data[1][2].number, Some(-3.0));
        assert_eq!(pie.data[1][3].number, None);
        assert_eq!(pie.data[1][4].number, Some(0.0));
        assert_eq!(
            chart("donut").flags,
            POLAR_CHART | DONUT_CHART | SEMICIRCULAR_CHART
        );
        assert_eq!(chart("donut").data[1][2].number, None);
        assert_eq!(chart("radial").flags, POLAR_CHART | RADIAL_CHART);
        assert!(
            page.snapshot
                .diagnostics
                .contains(&("negative-polar-chart-value", "pie".to_owned()))
        );

        let labels = vec!["\"A\""; MAX_CATEGORIES + 1].join(",");
        let values = vec!["1"; MAX_CATEGORIES + 1].join(",");
        let source = format!("root = PieChart([{labels}], [{values}])");
        let mut bounded = Session::new().unwrap();
        bounded.ingest(&source, 2).unwrap();
        assert_eq!(bounded.snapshot.nodes[0].data[0].len(), MAX_CATEGORIES);
        assert_eq!(bounded.snapshot.nodes[0].data[1].len(), MAX_CATEGORIES + 1);
        assert!(
            bounded
                .snapshot
                .diagnostics
                .contains(&("chart-size-limit", "root".to_owned()))
        );
    }

    #[test]
    fn bar_slots_preserve_grouping_and_signs() {
        let mut page = Session::new().unwrap();
        page.ingest(r#"root = Stack([horizontal, grouped, stacked])
horizontal = HorizontalBarChart(["A", "B"], [Series("One", [2, -3]), Series("Two", [5, null])], "stacked", "Value", "Category")
grouped = BarChart(["A"], [Series("One", [2]), Series("Two", [4]), Series("Three", [8]), Series("Four", [-3])], "grouped", null, null, null, {One: "G", Three: "G"})
stacked = BarChart(["A"], [Series("One", [2]), Series("Two", [-4])], "stacked", null, null, null, {One: "G", Two: "H"})
"#, 2).unwrap();
        let chart = |name| {
            page.snapshot
                .nodes
                .iter()
                .find(|node| node.statement == name)
                .unwrap()
        };
        let slots = |node: &Node| {
            node.data
                .iter()
                .skip(1)
                .map(|row| row[0].number.unwrap() as usize)
                .collect::<Vec<_>>()
        };
        let horizontal = chart("horizontal");
        assert_eq!(horizontal.kind, CHART);
        assert_eq!(horizontal.flags, HORIZONTAL_CHART);
        assert_eq!(slots(horizontal), vec![0, 0]);
        assert_eq!(horizontal.data[1][2].number, Some(-3.0));
        assert_eq!(horizontal.data[2][2].number, None);
        assert_eq!(slots(chart("grouped")), vec![0, 1, 0, 2]);
        assert_eq!(slots(chart("stacked")), vec![0, 0]);
    }

    #[test]
    fn line_and_area_chart_projection_carries_curves_and_gaps() {
        let mut page = Session::new().unwrap();
        page.ingest(concat!(
            "root = Stack([area, line, natural, plain, straight, unsupported])\n",
            "area = AreaChart([\"A\", \"B\", \"C\"], [Series(\"Revenue\", [5, null, -3])], \"step\", \"Quarter\", \"Value\", 200)\n",
            "line = LineChart([\"A\", \"B\"], [Series(\"Data\", [1, 2])], \"step\")\n",
            "natural = AreaChart([\"A\"], [Series(\"Data\", [1])], \"natural\")\n",
            "plain = LineChart([\"A\"], [Series(\"Data\", [1])])\n",
            "straight = LineChart([\"A\"], [Series(\"Data\", [1])], \"linear\")\n",
            "unsupported = AreaChart([\"A\"], [Series(\"Data\", [1])], \"cardinal\")\n",
        ), 2).unwrap();
        let chart = |statement: &str| {
            page.snapshot
                .nodes
                .iter()
                .find(|node| node.statement == statement)
                .unwrap()
        };
        let area = chart("area");
        assert_eq!(area.kind, CHART);
        assert_eq!(area.flags, LINE_CHART | AREA_CHART);
        assert_eq!(area.extent, CURVE_STEP);
        assert_eq!(area.aux, 200);
        assert_eq!(area.data[1][1].number, Some(5.0));
        assert_eq!(area.data[1][2].number, None);
        assert_eq!(area.data[1][3].number, Some(-3.0));
        assert_eq!(
            (chart("line").flags, chart("line").extent),
            (LINE_CHART, CURVE_STEP)
        );
        // Upstream draws its monotone curve unless a chart asks for another.
        assert_eq!(chart("natural").extent, CURVE_NATURAL);
        assert_eq!(chart("plain").extent, CURVE_NATURAL);
        assert_eq!(chart("straight").extent, CURVE_LINEAR);
        assert!(!chart("natural").data.is_empty());
        // The schema turns away a curve upstream lacks, and the chart keeps upstream's default.
        let unsupported = chart("unsupported");
        assert_eq!(unsupported.extent, CURVE_NATURAL);
        assert!(!unsupported.data.is_empty());
        let diagnosed = |code: &str, statement: &str| {
            page.snapshot
                .diagnostics
                .contains(&(code, statement.to_owned()))
        };
        assert!(diagnosed("type-mismatch", "unsupported"));
        assert!(!diagnosed("type-mismatch", "natural"));
        assert!(!diagnosed("unsupported-chart-variant", "natural"));
    }

    #[test]
    fn choice_keys_and_values_survive_reordering() {
        let mut page = Session::new().unwrap();
        page.ingest(concat!(
            "root = Stack([pick, send])\n",
            "pick = Select(\"topic\", [SelectItem(\"1\", \"Same label\"), SelectItem(\"2\", \"Same label\")])\n",
            "send = Button(\"Send\")\n",
        ), 2).unwrap();
        let key = page.snapshot.nodes[1].key.clone();
        page.select(1, 1).unwrap();
        assert_eq!(page.snapshot.nodes[1].aux, 1);
        assert_eq!(page.apply_edit("pick = Select(\"topic\", [SelectItem(\"2\", \"Same label\"), SelectItem(\"1\", \"Same label\")])", 1024).unwrap(), EditOutcome::Applied);
        assert_eq!(page.snapshot.nodes[1].key, key);
        assert_eq!(page.snapshot.nodes[1].aux, 0);
        page.click(2).unwrap();
        assert!(
            page.events[0]
                .form_json
                .contains(r#""topic":{"componentType":"select","value":"2"}"#)
        );
    }

    #[test]
    fn a_table_with_component_cells_becomes_a_grid_of_controls() {
        let mut page = Session::new().unwrap();
        page.ingest(
            r#"$people = [{name: "Ada", state: "Active"}, {name: "Lin", state: "Away"}]
root = Stack([people])
people = Table([Col("Name", $people.name), Col("Status", @Each($people, "p", Tag(p.state, null, "sm", "success"))), Col("Actions", @Each($people, "p", Button("Edit", @ToAssistant("Edit " + p.name))), "action")])
"#,
            2,
        )
        .unwrap();
        let grid = page
            .snapshot
            .nodes
            .iter()
            .position(|node| node.statement == "people")
            .unwrap();
        assert_eq!(page.snapshot.nodes[grid].kind, TABLE_GRID);
        assert_eq!(page.snapshot.nodes[grid].aux, 3);
        let cells: Vec<_> = page
            .snapshot
            .nodes
            .iter()
            .filter(|node| node.parent == grid)
            .map(|node| (node.component.as_str(), node.text.as_str(), node.bold))
            .collect();
        assert_eq!(
            cells,
            [
                ("Label", "Name", true),
                ("Label", "Status", true),
                ("Label", "Actions", true),
                ("Label", "Ada", false),
                ("Tag", "Active", false),
                ("Button", "Edit", false),
                ("Label", "Lin", false),
                ("Tag", "Away", false),
                ("Button", "Edit", false),
            ]
        );
        assert!(page.snapshot.diagnostics.is_empty());
        let lin = page
            .snapshot
            .nodes
            .iter()
            .rposition(|node| node.kind == BUTTON)
            .unwrap();
        page.click(lin).unwrap();
        assert_eq!(page.events.len(), 1);
        assert_eq!(page.events[0].message, "Edit Lin");
    }

    #[test]
    fn grid_rows_draw_on_their_own_budget_and_stop_at_a_whole_row() {
        let grid_of = |page: &Session| {
            let grid = page
                .snapshot
                .nodes
                .iter()
                .position(|node| node.kind == TABLE_GRID)
                .unwrap();
            let cells = page
                .snapshot
                .nodes
                .iter()
                .filter(|node| node.parent == grid)
                .count();
            (grid, cells)
        };
        let limited = |page: &Session| {
            page.snapshot
                .diagnostics
                .contains(&("table-size-limit", "t".to_owned()))
        };

        let ingest = |rows: usize, cell: &str| {
            let list: Vec<_> = (1..=rows).map(|row| row.to_string()).collect();
            let mut page = Session::new().unwrap();
            page.ingest(
                &format!(
                    "$rows = [{}]\nroot = Stack([t, TextContent(\"After\")])\nt = Table([Col(\"Item\", $rows), Col(\"Open\", @Each($rows, \"r\", {cell}))])\n",
                    list.join(", ")
                ),
                2,
            )
            .unwrap();
            page
        };

        // 900 button rows outgrow the general budget, which the rest of the page keeps.
        let page = ingest(900, r#"Button("Open", @ToAssistant("Open"))"#);
        assert_eq!(grid_of(&page).1, 2 * 901);
        assert!(!limited(&page));
        assert!(page.snapshot.nodes.iter().any(|node| node.text == "After"));

        // Rows of five controls fill the grid budget partway; the last row is whole.
        let page = ingest(
            900,
            r#"Stack([Button("Open", @ToAssistant("Open")), Button("Copy", @ToAssistant("Copy")), Button("Share", @ToAssistant("Share"))])"#,
        );
        let (grid, cells) = grid_of(&page);
        assert_eq!(cells % 2, 0);
        assert!(cells / 2 - 1 < 900);
        assert!(page.snapshot.grid_nodes <= crate::MAX_GRID_NODES);
        let last = page
            .snapshot
            .nodes
            .iter()
            .rposition(|node| node.parent == grid)
            .unwrap();
        assert_eq!(page.snapshot.nodes[last].component, "Stack");
        assert!(limited(&page));
        assert!(page.snapshot.nodes.iter().any(|node| node.text == "After"));

        let page = ingest(MAX_TABLE_ROWS + 1, r#"Tag("x")"#);
        assert_eq!(grid_of(&page).1, 2 * (MAX_TABLE_ROWS + 1));
        assert!(limited(&page));
    }

    #[test]
    fn duplicate_tabs_and_wide_tables_have_bounded_projection() {
        let mut page = Session::new().unwrap();
        let mut source = String::from(concat!(
            "root = Stack([tabs, table])\n",
            "tabs = Tabs([TabItem(\"a\", \"First\", [TextContent(\"One\")]), TabItem(\"a\", \"Duplicate\", [TextContent(\"Two\")])])\n",
            "table = Table([",
        ));
        source.push_str(&vec!["Col(\"Name\", [\"Value\"])"; MAX_COLUMNS + 1].join(","));
        source.push_str("])\n");
        page.ingest(&source, 2).unwrap();
        assert_eq!(
            page.snapshot
                .nodes
                .iter()
                .filter(|node| node.kind == PAGE)
                .count(),
            1
        );
        let table = page
            .snapshot
            .nodes
            .iter()
            .find(|node| node.kind == TABLE)
            .unwrap();
        assert_eq!(table.data[0].len(), MAX_COLUMNS);
        assert!(
            page.snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "duplicate-tab-value")
        );
        assert!(
            page.snapshot
                .diagnostics
                .iter()
                .any(|(code, _)| *code == "table-size-limit")
        );
    }

    #[test]
    fn only_discrete_sliders_mark_their_steps() {
        let mut page = Session::new().unwrap();
        page.ingest(
            concat!(
                "root = Stack([a, b, c, d])\n",
                "a = Slider(\"a\", \"discrete\", 0, 6, 1, [3])\n",
                "b = Slider(\"b\", \"continuous\", 0, 6, 1, [3])\n",
                "c = Slider(\"c\", \"discrete\", 0, 10, 1, [2, 7])\n",
                "d = Slider(\"d\", \"continuous\", 0, 10, 1, [2, 7])\n",
            ),
            2,
        )
        .unwrap();
        let nodes = &page.snapshot.nodes;
        assert_eq!(
            [nodes[1].kind, nodes[2].kind, nodes[3].kind, nodes[4].kind],
            [SLIDER, SLIDER, SLIDER_RANGE, SLIDER_RANGE]
        );
        let marked = nodes[1..5]
            .iter()
            .map(|node| node.flags & SLIDER_DISCRETE != 0)
            .collect::<Vec<_>>();
        assert_eq!(marked, [true, false, true, false]);
    }

    #[test]
    fn date_and_slider_reject_unsupported_bounds() {
        assert!(is_iso_date("2000-02-29"));
        assert!(!is_iso_date("1900-02-29"));
        assert!(!is_iso_date("2024-02-31"));
        assert!(!is_iso_date("2024-00-01"));
        assert!(!is_iso_date("2024-01-01T00:00:00"));
        let mut page = Session::new().unwrap();
        page.ingest(
            concat!(
                "root = Stack([bad, range, send])\n",
                "bad = Slider(\"bad\", \"discrete\", 0, 1, 0.00001)\n",
                "$span = {from: \"2024-01-01T00:00\"}\n",
                "range = DatePicker(\"range\", \"range\", null, $span)\n",
                "send = Button(\"Send\")\n",
            ),
            2,
        )
        .unwrap();
        assert_eq!(page.snapshot.nodes[1].kind, LABEL);
        assert_eq!(page.snapshot.nodes[2].kind, DATE_RANGE);
        assert_eq!(page.snapshot.nodes[2].text, "");
        assert!(
            page.snapshot
                .diagnostics
                .contains(&("invalid-date-value", "range".to_owned()))
        );
        page.click(3).unwrap();
        assert!(page.events.is_empty());
    }
}
