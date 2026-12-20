use super::{Element, HashSet, Library, SCHEMA, Text, Value, slice};
use openui_lang::library::{Component, Param, is_reserved};
use openui_lang::schema;
use serde_json::json;

const MAX_COMPONENTS: usize = 32;
const MAX_PROPERTIES: usize = 16;
const STRING: u32 = 1;
const NUMBER: u32 = 2;
const BOOLEAN: u32 = 3;

#[repr(C)]
pub struct NativePropertySpec {
    name: Text,
    kind: u32,
    required: bool,
}

#[repr(C)]
pub struct NativeComponentSpec {
    name: Text,
    properties: *const NativePropertySpec,
    count: usize,
}

#[repr(C)]
#[derive(Default)]
pub struct NativeValueView {
    text: Text,
    number: f64,
    kind: u32,
    boolean: bool,
}

impl From<&Value> for NativeValueView {
    fn from(value: &Value) -> Self {
        match value {
            Value::Str(text) => Self {
                text: Text::from(text),
                kind: STRING,
                ..Self::default()
            },
            Value::Num(number) => Self {
                number: *number,
                kind: NUMBER,
                ..Self::default()
            },
            Value::Bool(boolean) => Self {
                boolean: *boolean,
                kind: BOOLEAN,
                ..Self::default()
            },
            _ => Self::default(),
        }
    }
}

fn identifier(name: &str) -> bool {
    let mut bytes = name.bytes();
    name.len() <= 64
        && bytes
            .next()
            .is_some_and(|first| first.is_ascii_alphabetic())
        && bytes.all(|ch| ch.is_ascii_alphanumeric() || ch == b'_')
}

unsafe fn specs<'a, T>(data: *const T, count: usize, limit: usize) -> Result<&'a [T], ()> {
    if count == 0 {
        return Ok(&[]);
    }
    if data.is_null() || count > limit {
        return Err(());
    }
    Ok(unsafe { slice::from_raw_parts(data, count) })
}

// Both arrays are borrowed from the host for this call and copied into the runtime library.
pub(super) unsafe fn library(
    components: *const NativeComponentSpec,
    count: usize,
) -> Result<(Library, HashSet<String>), ()> {
    let mut library = Library::from_text(SCHEMA).map_err(|_| ())?;
    let mut names = HashSet::new();
    for component in unsafe { specs(components, count, MAX_COMPONENTS) }? {
        let name = unsafe { component.name.read() }?;
        if !identifier(name)
            || !name.as_bytes()[0].is_ascii_uppercase()
            || library.components.contains_key(name)
            || library.calls.contains_key(name)
            || is_reserved(name)
        {
            return Err(());
        }
        let mut properties = HashSet::new();
        let params = unsafe { specs(component.properties, component.count, MAX_PROPERTIES) }?
            .iter()
            .map(|property| {
                let name = unsafe { property.name.read() }?;
                if !identifier(name) || !properties.insert(name) {
                    return Err(());
                }
                let kind = match property.kind {
                    STRING => "string",
                    NUMBER => "number",
                    BOOLEAN => "boolean",
                    _ => return Err(()),
                };
                Ok(Param {
                    name: name.into(),
                    required: property.required,
                    default: None,
                    schema: Some(json!({"type": kind})),
                    bindable: false,
                })
            })
            .collect::<Result<Vec<_>, ()>>()?;
        let signature = schema::signature(name, &params);
        library.components.insert(
            name.into(),
            Component {
                params,
                description: String::new(),
                signature,
            },
        );
        names.insert(name.into());
    }
    Ok((library, names))
}

pub(super) fn values(element: &Element, definition: &Component) -> Option<Vec<Value>> {
    definition
        .params
        .iter()
        .map(|param| {
            let value = element.props.get(&param.name).unwrap_or(&Value::Null);
            match (
                param.schema.as_ref().and_then(|s| s["type"].as_str()),
                value,
            ) {
                (Some("string"), Value::Str(_)) | (Some("boolean"), Value::Bool(_)) => {
                    Some(value.clone())
                }
                (Some("number"), Value::Num(number)) if number.is_finite() => Some(value.clone()),
                _ if !param.required => Some(Value::Null),
                _ => None,
            }
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn native_schema_rejects_shadowing_and_duplicate_parameters() {
        let property = || NativePropertySpec {
            name: Text::from("value"),
            kind: NUMBER,
            required: true,
        };
        let props = [property(), property()];
        for name in ["Stack", "ToAssistant", "Query", "Invalid name"] {
            let spec = NativeComponentSpec {
                name: Text::from(name),
                properties: props.as_ptr(),
                count: 1,
            };
            assert!(unsafe { library(&spec, 1) }.is_err());
        }
        let mut spec = NativeComponentSpec {
            name: Text::from("TestControl"),
            properties: props.as_ptr(),
            count: 2,
        };
        assert!(unsafe { library(&spec, 1) }.is_err());
        spec.count = 1;
        let (library, names) = unsafe { library(&spec, 1) }.unwrap();
        assert!(names.contains("TestControl"));
        assert_eq!(
            library.component("TestControl").unwrap().params[0].schema,
            Some(json!({"type": "number"}))
        );
    }
    #[test]
    fn native_values_resolve_in_position_order_as_streaming_continues() {
        use super::super::{Arc, NATIVE, Session};

        let props = [
            NativePropertySpec {
                name: Text::from("label"),
                kind: STRING,
                required: true,
            },
            NativePropertySpec {
                name: Text::from("value"),
                kind: NUMBER,
                required: true,
            },
            NativePropertySpec {
                name: Text::from("enabled"),
                kind: BOOLEAN,
                required: false,
            },
        ];
        let spec = NativeComponentSpec {
            name: Text::from("TestControl"),
            properties: props.as_ptr(),
            count: props.len(),
        };
        let (library, names) = unsafe { library(&spec, 1) }.unwrap();
        let mut session = Session::with_library(Arc::new(library));
        session.native_names = Arc::new(names);
        session
            .ingest(
                "root = Stack([control])\ncontrol = TestControl(\"label\", future)\n",
                0,
            )
            .unwrap();
        assert!(
            session
                .snapshot
                .nodes
                .iter()
                .all(|node| node.kind != NATIVE)
        );
        session.ingest("future = 5\n", 1).unwrap();
        let node = session
            .snapshot
            .nodes
            .iter()
            .find(|node| node.kind == NATIVE)
            .unwrap();
        assert_eq!(
            node.native_values,
            [Value::Str("label".into()), Value::Num(5.0), Value::Null]
        );
    }
}
