use super::*;
use openui_lang::eval::{Eval, Host};
use openui_lang::value::Map;
use serde_json::{Value as Json, json};
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};

const FIXTURES: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../../tests/conformance/upstream/1.0"
);

struct End<'a>(&'a Runtime);

impl Host for End<'_> {
    fn state(&self, name: &str) -> Value {
        self.0.store().get(name).cloned().unwrap_or(Value::Null)
    }

    fn result(&self, name: &str) -> Value {
        let parsed = self.0.parsed();
        if let Some(query) = parsed.queries.iter().find(|query| query.id == name) {
            return query.defaults.as_ref().map_or(Value::Null, |node| {
                Eval::new(self.0.library(), self).eval(node, false)
            });
        }
        if parsed.mutations.iter().any(|mutation| mutation.id == name) {
            return Value::from_json(&json!({"status": "idle", "data": null, "error": null}));
        }
        Value::Null
    }
}

fn summary(value: &Value, runtime: &Runtime) -> Json {
    match value {
        Value::Element(element) => {
            let props: BTreeMap<_, _> = element
                .props
                .iter()
                .map(|(name, value)| (name, summary(value, runtime)))
                .filter(|(_, value)| !value.is_null())
                .collect();
            json!({"type": element.name, "props": props})
        }
        Value::Map(entries) => Json::Object(
            entries
                .iter()
                .map(|(name, value)| (name.clone(), summary(value, runtime)))
                .collect(),
        ),
        Value::List(entries) => Json::Array(
            entries
                .iter()
                .map(|value| summary(value, runtime))
                .collect(),
        ),
        Value::Plan(plan) => {
            let events: Vec<_> = plan.steps.iter().map(|step| match step {
                Step::ToAssistant { message, context: None } => json!({"action": "ToAssistant", "args": [message]}),
                Step::ToAssistant { message, context: Some(context) } => {
                    json!({"action": "ToAssistant", "args": [message, summary(context, runtime)]})
                }
                Step::OpenUrl { url } => json!({"action": "OpenUrl", "args": [url]}),
                Step::Set { target, value } => {
                    let evaluated = Eval::new(runtime.library(), &End(runtime)).eval(value, false);
                    json!({"action": "Set", "args": [target, summary(&evaluated, runtime)]})
                }
                Step::Reset { targets } => json!({"action": "Reset", "args": targets}),
                Step::Run { statement, .. } => json!({"action": "Run", "args": [statement]}),
                Step::Custom { name, params } => {
                    let args: Vec<_> = runtime.library().action(name).unwrap().params.iter()
                        .map(|param| params.get(&param.name).map_or(Json::Null, |value| summary(value, runtime)))
                        .collect();
                    json!({"action": name, "args": args})
                }
            }).collect();
            json!({"actions": events})
        }
        _ => value.to_json(),
    }
}

fn actual(session: &Session) -> Json {
    let parsed = session.runtime.parsed();
    let (tree, problems) = session.runtime.tree();
    let errors: Vec<_> = parsed.errors.iter().chain(&problems).collect();
    json!({
        "root": tree.map(|element| summary(&Value::Element(Box::new(element)), &session.runtime)),
        "errors": errors.iter().map(|problem| json!({
            "code": problem.code, "statementId": problem.statement_id,
        })).collect::<Vec<_>>(),
        "errorObjects": errors,
        "unresolved": parsed.unresolved,
        "orphans": parsed.orphans,
        "incomplete": parsed.incomplete,
        "state": Value::Map(parsed.state.clone()).to_json(),
        "statements": parsed.statements.keys().collect::<Vec<_>>(),
    })
}

fn match_records(expected: &Json, observed: &Json, allow_extra: bool) -> bool {
    let mut expected: Vec<_> = expected.as_array().unwrap().iter().collect();
    let mut remaining: Vec<_> = observed.as_array().unwrap().iter().collect();
    expected.sort_by_key(|record| std::cmp::Reverse(record.as_object().unwrap().len()));
    expected.iter().all(|record| {
        let Some(index) = remaining.iter().position(|actual| {
            record
                .as_object()
                .unwrap()
                .iter()
                .all(|(key, value)| &actual[key] == value)
        }) else {
            return false;
        };
        remaining.swap_remove(index);
        true
    }) && (allow_extra || remaining.is_empty())
}

fn sorted_set(value: &Json) -> BTreeSet<&str> {
    value
        .as_array()
        .unwrap()
        .iter()
        .map(|item| item.as_str().unwrap())
        .collect()
}

fn differences(expected: &Json, observed: &Json) -> Vec<String> {
    expected
        .as_object()
        .unwrap()
        .iter()
        .filter_map(|(key, value)| {
            let observed = &observed[key];
            let equal = match key.as_str() {
                "errors" => match_records(value, observed, false),
                "errorObjects" => match_records(value, observed, true),
                "unresolved" | "orphans" => sorted_set(value) == sorted_set(observed),
                _ => value == observed,
            };
            (!equal).then(|| format!("{key}: expected {value}, got {observed}"))
        })
        .collect()
}

fn optional_file(path: &Path, name: &str) -> Option<String> {
    match std::fs::read_to_string(path.join(name)) {
        Ok(text) => Some(text),
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => None,
        Err(error) => panic!("could not read {name} for {}: {error}", path.display()),
    }
}

fn fixture_session(library: &Arc<Library>) -> Session {
    let mut session = Session::with_library(library.clone());
    assert!(session.runtime.define_function("Upper", |args| {
        Ok(Value::Str(
            args.get("text")
                .and_then(Value::as_str)
                .unwrap_or("")
                .to_uppercase(),
        ))
    }));
    session
}

fn run_case(case: &Path, library: &Arc<Library>) -> Vec<String> {
    if let Some(text) = optional_file(case, "validation.json") {
        let expected: Json = serde_json::from_str(&text).unwrap();
        return expected["cases"]
            .as_array()
            .unwrap()
            .iter()
            .enumerate()
            .filter_map(|(index, test)| {
                let rules = rules::parse(&Value::from_json(&test["rules"]));
                let valid = rules::check(&Value::from_json(&test["value"]), &rules).is_none();
                (json!(valid) != test["valid"]).then(|| format!("validation {index}: got {valid}"))
            })
            .collect();
    }

    let expected: Json =
        serde_json::from_str(&optional_file(case, "expected.json").unwrap()).unwrap();
    let mut errors = Vec::new();
    let mut session = fixture_session(library);
    if let Some(text) = optional_file(case, "chunks.json") {
        let chunks: Vec<String> = serde_json::from_str(&text).unwrap();
        let mut streamed = fixture_session(library);
        for chunk in &chunks {
            streamed.ingest(chunk, 0).unwrap();
        }
        streamed.ingest("", 1).unwrap();
        errors.extend(
            differences(&expected, &actual(&streamed))
                .into_iter()
                .map(|e| format!("stream: {e}")),
        );
        session.ingest(&chunks.concat(), 2).unwrap();
    } else {
        let input = optional_file(case, "input.oui").unwrap();
        session.ingest(&input, 2).unwrap();
        if let Some(patch) = optional_file(case, "patch.oui") {
            assert_eq!(
                session.apply_edit(&patch, 1024 * 1024).unwrap(),
                EditOutcome::Applied
            );
        }
    }
    errors.extend(differences(&expected, &actual(&session)));
    if case
        .file_name()
        .unwrap()
        .to_string_lossy()
        .contains("-roundtrip-")
    {
        let tree = session.runtime.tree().0.expect("fixture rendered no tree");
        let source = openui_lang::serialize::program(&tree, &Map::new(), library);
        session = fixture_session(library);
        session.ingest(&source, 2).unwrap();
        if actual(&session)["root"] != expected["root"] {
            errors.push(format!(
                "roundtrip: input {source:?}, got {}",
                actual(&session)["root"]
            ));
        }
    }
    errors
}

fn directories(path: &Path) -> Vec<PathBuf> {
    let mut dirs: Vec<_> = std::fs::read_dir(path)
        .unwrap()
        .map(|item| item.unwrap())
        .filter(|item| item.file_type().unwrap().is_dir())
        .map(|item| item.path())
        .collect();
    dirs.sort();
    dirs
}

#[test]
fn pinned_level_one() {
    let root = Path::new(FIXTURES);
    let library =
        Arc::new(Library::from_text(&optional_file(root, "library.json").unwrap()).unwrap());
    let mut report = BTreeMap::new();
    for area in directories(root) {
        for case in directories(&area) {
            let id = case
                .strip_prefix(root)
                .unwrap()
                .to_string_lossy()
                .replace('\\', "/");
            let differences = run_case(&case, &library);
            report.insert(id, differences);
        }
    }
    if let Some(path) = std::env::var_os("OPENUIWX_CONFORMANCE_REPORT") {
        std::fs::write(path, serde_json::to_string_pretty(&report).unwrap() + "\n").unwrap();
    }
    assert_eq!(report.len(), 59);
    let failures: Vec<_> = report
        .iter()
        .filter(|(_, diffs)| !diffs.is_empty())
        .collect();
    eprintln!(
        "{} of {} pinned program and validation cases pass through the adapter",
        report.len() - failures.len(),
        report.len()
    );
    assert!(failures.is_empty(), "{failures:#?}");
}

#[derive(Default)]
struct FixtureHost {
    answers: BTreeMap<String, Json>,
    calls: Vec<Json>,
    events: Vec<Json>,
}

impl FixtureHost {
    fn drain(&mut self, session: &mut Session) {
        for _ in 0..128 {
            self.events.extend(session.events.drain(..).map(|event| {
                json!({
                    "type": event.action,
                    "humanFriendlyMessage": event.message,
                    "params": serde_json::from_str::<Json>(&event.params_json).unwrap(),
                    "formName": (!event.form_name.is_empty()).then_some(event.form_name),
                    "formState": serde_json::from_str::<Json>(&event.form_json).unwrap(),
                })
            }));
            let Some(request) = session
                .tools
                .pending
                .first_key_value()
                .map(|(_, request)| request)
            else {
                return;
            };
            let id = request.id;
            let call = json!({
                "tool": request.tool,
                "args": serde_json::from_str::<Json>(&request.args).unwrap(),
            });
            let response = self.answers.get(&request.tool).map(Json::to_string);
            if let Some(response) = &response {
                if self.calls.last() != Some(&call) {
                    self.calls.push(call);
                }
                if request.mutation {
                    let _ = session
                        .tools
                        .confirm(&mut session.runtime, id, true)
                        .unwrap()
                        .unwrap();
                }
                let events = session
                    .tools
                    .complete(&mut session.runtime, id, true, response)
                    .unwrap()
                    .unwrap();
                session.project(events).unwrap();
            } else {
                if request.mutation {
                    let events = session
                        .tools
                        .confirm(&mut session.runtime, id, false)
                        .unwrap()
                        .unwrap();
                    session.project(events).unwrap();
                } else {
                    let events = session
                        .tools
                        .complete(&mut session.runtime, id, false, "Fixture tool unavailable")
                        .unwrap()
                        .unwrap();
                    session.project(events).unwrap();
                }
            }
        }
        panic!("fixture produced too many tool effects");
    }
}

fn run_interaction(case: &Path, fixture: &Json, library: &Arc<Library>) -> Vec<String> {
    let mut session = fixture_session(library);
    session
        .allowed_actions
        .extend(["open_url".into(), "CopyToClipboard".into()]);
    let steps = fixture["interactions"].as_array().unwrap();
    for step in steps {
        if let Some(tool) = step["tool"].as_str() {
            session.tools.allow(tool, false);
            session.tools.allow(tool, true);
        }
    }
    let mut host = FixtureHost::default();
    let prefix = steps
        .iter()
        .take_while(|step| step["tool"].is_string())
        .count();
    for step in &steps[..prefix] {
        host.answers.insert(
            step["tool"].as_str().unwrap().to_owned(),
            step["result"].clone(),
        );
    }
    session
        .ingest(&optional_file(case, "input.oui").unwrap(), 2)
        .unwrap();
    host.drain(&mut session);

    for step in &steps[prefix..] {
        if let Some(tool) = step["tool"].as_str() {
            host.answers.insert(tool.to_owned(), step["result"].clone());
            continue;
        }
        let entry = step.get("type");
        let id = entry
            .map_or(&step["click"], |input| &input[0])
            .as_str()
            .unwrap();
        let Some(index) = session
            .snapshot
            .nodes
            .iter()
            .position(|node| node.statement == id)
        else {
            return vec![format!("No interactive widget for {id}")];
        };
        match entry {
            Some(input) => session.input(index, input[1].as_str().unwrap()).unwrap(),
            None => session.click(index).unwrap(),
        }
        host.drain(&mut session);
    }

    let expected = &fixture["expected"];
    let mut errors = Vec::new();
    let events = expected["events"].as_array().unwrap();
    if events.len() != host.events.len()
        || !events.iter().zip(&host.events).all(|(want, got)| {
            want.as_object()
                .unwrap()
                .iter()
                .all(|(key, value)| &got[key] == value)
        })
    {
        errors.push(format!(
            "events: expected {}, got {}",
            expected["events"],
            json!(host.events)
        ));
    }
    if let Some(calls) = expected.get("toolCalls") {
        if *calls != json!(host.calls) {
            errors.push(format!(
                "toolCalls: expected {calls}, got {}",
                json!(host.calls)
            ));
        }
    }
    if let Some(state) = expected["state"].as_object() {
        for (key, value) in state {
            let observed = session
                .runtime
                .store()
                .get(key)
                .map_or(Json::Null, Value::to_json);
            if *value != observed {
                errors.push(format!("state {key}: expected {value}, got {observed}"));
            }
        }
    }
    errors
}

#[test]
fn pinned_level_two_headless() {
    let root = Path::new(FIXTURES);
    let library =
        Arc::new(Library::from_text(&optional_file(root, "library.json").unwrap()).unwrap());
    let mut report = BTreeMap::new();
    for area in directories(root) {
        for case in directories(&area) {
            if let Some(text) = optional_file(&case, "interactions.json") {
                let id = case
                    .strip_prefix(root)
                    .unwrap()
                    .to_string_lossy()
                    .replace('\\', "/");
                report.insert(
                    id,
                    run_interaction(&case, &serde_json::from_str(&text).unwrap(), &library),
                );
            }
        }
    }
    if let Some(path) = std::env::var_os("OPENUIWX_INTERACTION_REPORT") {
        std::fs::write(path, serde_json::to_string_pretty(&report).unwrap() + "\n").unwrap();
    }
    assert_eq!(report.len(), 12);
    let failures: Vec<_> = report
        .iter()
        .filter(|(_, diffs)| !diffs.is_empty())
        .collect();
    eprintln!(
        "{} of {} pinned headless interactions pass",
        report.len() - failures.len(),
        report.len()
    );
    assert!(failures.is_empty(), "{failures:#?}");
}

#[test]
#[ignore = "Run with the generated TypeScript oracle using OPENUIWX_DIFFERENTIAL_ORACLE"]
fn compare_stream_prefixes_to_typescript() {
    let path =
        std::env::var_os("OPENUIWX_DIFFERENTIAL_ORACLE").expect("set OPENUIWX_DIFFERENTIAL_ORACLE");
    let oracle: Json = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    let library = Arc::new(
        Library::from_text(&optional_file(Path::new(FIXTURES), "library.json").unwrap()).unwrap(),
    );
    let mut summary = BTreeMap::new();
    let (mut total, mut failures) = (0, 0);
    for (case, sequences) in oracle.as_object().unwrap() {
        for (name, sequence) in sequences.as_object().unwrap() {
            let mut session = fixture_session(&library);
            let chunks = sequence["chunks"].as_array().unwrap();
            let prefixes = sequence["prefixes"].as_array().unwrap();
            assert_eq!(chunks.len(), prefixes.len());
            let mut mismatches = Vec::new();
            for (index, (chunk, expected)) in chunks.iter().zip(prefixes).enumerate() {
                session.ingest(chunk.as_str().unwrap(), 0).unwrap();
                let observed = actual(&session);
                total += 1;
                if observed["root"] != *expected {
                    mismatches.push(index + 1);
                    failures += 1;
                }
            }
            session.ingest("", 1).unwrap();
            total += 1;
            let final_match = actual(&session)["root"] == sequence["final"];
            failures += usize::from(!final_match);
            summary.insert(format!("{case}/{name}"), json!({"prefixes": chunks.len(), "mismatches": mismatches, "finalMatch": final_match}));
        }
    }
    if let Some(path) = std::env::var_os("OPENUIWX_DIFFERENTIAL_REPORT") {
        let report = json!({"comparisons": total, "mismatches": failures, "sequences": summary});
        std::fs::write(path, serde_json::to_string_pretty(&report).unwrap() + "\n").unwrap();
    }
    eprintln!(
        "{} of {total} root comparisons match TypeScript",
        total - failures
    );
    assert_eq!(failures, 0, "{summary:#?}");
}
