use std::collections::{BTreeMap, HashSet, VecDeque};

use openui_lang::Value;
use openui_lang::runtime::{Effect, Event, Runtime, ToolError};

const MAX_PENDING: usize = 32;
const MAX_EFFECTS: usize = 1024;
const TIMEOUT_MS: u64 = 30_000;
pub(super) const MAX_JSON_BYTES: usize = 1024 * 1024;

#[derive(Clone, Default)]
pub(super) struct Origin {
    pub component: String,
    pub statement: String,
}

pub(super) struct Request {
    pub id: u64,
    pub statement: String,
    pub tool: String,
    pub args: String,
    pub mutation: bool,
    pub confirmed: bool,
    deadline: u64,
    origin: Origin,
}

#[derive(Default)]
pub(super) struct Tools {
    allowed: HashSet<(String, bool)>,
    pub pending: BTreeMap<u64, Request>,
    pub diagnostics: Vec<(&'static str, String)>,
    time: u64,
}

impl Tools {
    pub fn set_time(&mut self, millis: u64) {
        self.time = self.time.max(millis);
    }
    pub fn allow(&mut self, name: &str, mutation: bool) {
        self.allowed.insert((name.to_owned(), mutation));
    }

    pub fn mutation_pending(&self) -> bool {
        self.pending.values().any(|request| request.mutation)
    }

    pub fn reduce(
        &mut self,
        runtime: &mut Runtime,
        effects: Vec<Effect>,
        origin: Origin,
    ) -> Result<Vec<(Event, Origin)>, ()> {
        self.pending.retain(|id, _| runtime.has_pending_fetch(*id));
        self.diagnostics.retain(|(_, name)| {
            runtime
                .parsed()
                .queries
                .iter()
                .any(|query| query.id == *name)
                || runtime
                    .parsed()
                    .mutations
                    .iter()
                    .any(|mutation| mutation.id == *name)
        });

        let mut queue: VecDeque<Effect> = effects.into();
        let mut events = Vec::new();
        let mut count = 0;
        while let Some(effect) = queue.pop_front() {
            count += 1;
            if count > MAX_EFFECTS {
                return Err(());
            }

            match effect {
                Effect::Fetch {
                    id,
                    statement,
                    tool,
                    args,
                    mutation,
                } => {
                    if !runtime.has_pending_fetch(id) {
                        continue;
                    }
                    self.pending.retain(|_, request| {
                        request.statement != statement || request.mutation != mutation
                    });

                    let allowed = self.allowed.contains(&(tool.clone(), mutation));
                    let payload = args.to_json().to_string();
                    let rejected = if !allowed {
                        Some((
                            "tool-not-allowed",
                            ToolError::NotFound { tools: Vec::new() },
                        ))
                    } else if !matches!(args, Value::Map(_)) || payload.len() > MAX_JSON_BYTES {
                        Some((
                            "tool-arguments-rejected",
                            ToolError::Failed("Invalid tool arguments".into()),
                        ))
                    } else if self.pending.len() >= MAX_PENDING {
                        Some((
                            "tool-capacity",
                            ToolError::Failed("Tool capacity reached".into()),
                        ))
                    } else {
                        None
                    };
                    if let Some((code, error)) = rejected {
                        self.record(code, &statement);
                        queue.extend(runtime.deliver(id, Err(error), self.time));
                        continue;
                    }
                    self.pending.insert(
                        id,
                        Request {
                            id,
                            statement,
                            tool,
                            args: payload,
                            mutation,
                            confirmed: !mutation,
                            deadline: self.time.saturating_add(TIMEOUT_MS),
                            origin: origin.clone(),
                        },
                    );
                }
                Effect::Event(event) => events.push((event, origin.clone())),
                Effect::Redraw | Effect::Wake { .. } => {}
            }
        }
        Ok(events)
    }

    pub fn advance(
        &mut self,
        runtime: &mut Runtime,
        millis: u64,
    ) -> Result<Option<Vec<(Event, Origin)>>, ()> {
        self.set_time(millis);
        let overdue: Vec<_> = self
            .pending
            .values()
            .filter(|request| request.deadline <= self.time)
            .map(|request| request.id)
            .collect();
        let expired_request = !overdue.is_empty();
        let mut events = Vec::new();
        for id in overdue {
            if let Some(request) = self.pending.remove(&id) {
                self.record("tool-timeout", &request.statement);
                let effects = runtime.deliver(
                    id,
                    Err(ToolError::Failed("Tool timed out".into())),
                    self.time,
                );
                events.extend(self.reduce(runtime, effects, request.origin)?);
            }
        }
        let effects = runtime.tick(self.time);
        if !expired_request
            && effects
                .iter()
                .all(|effect| matches!(effect, Effect::Wake { .. }))
        {
            return Ok(None);
        }
        events.extend(self.reduce(runtime, effects, Origin::default())?);
        Ok(Some(events))
    }

    pub fn confirm(
        &mut self,
        runtime: &mut Runtime,
        id: u64,
        approved: bool,
    ) -> Result<Option<Vec<(Event, Origin)>>, ()> {
        let Some(request) = self.pending.get_mut(&id) else {
            return Ok(None);
        };
        if !request.mutation || request.confirmed {
            return Ok(None);
        }
        if approved {
            request.confirmed = true;
            return Ok(Some(Vec::new()));
        }
        let request = self.pending.remove(&id).ok_or(())?;
        self.record("mutation-declined", &request.statement);
        let effects = runtime.deliver(
            id,
            Err(ToolError::Failed("Mutation declined".into())),
            self.time,
        );
        Ok(Some(self.reduce(runtime, effects, request.origin)?))
    }

    pub fn complete(
        &mut self,
        runtime: &mut Runtime,
        id: u64,
        success: bool,
        payload: &str,
    ) -> Result<Option<Vec<(Event, Origin)>>, ()> {
        if !self
            .pending
            .get(&id)
            .is_some_and(|request| request.confirmed)
        {
            return Ok(None);
        }
        let result = if success {
            if payload.len() > MAX_JSON_BYTES {
                return Ok(None);
            }
            let Ok(json) = serde_json::from_str(payload) else {
                return Ok(None);
            };
            Ok(Value::from_json(&json))
        } else {
            Err(ToolError::Failed("Tool request failed".into()))
        };
        let request = self.pending.remove(&id).ok_or(())?;
        if !success {
            self.record("tool-error", &request.statement);
        } else {
            self.diagnostics
                .retain(|(_, statement)| *statement != request.statement);
        }
        let effects = runtime.deliver(id, result, self.time);
        Ok(Some(self.reduce(runtime, effects, request.origin)?))
    }

    fn record(&mut self, code: &'static str, statement: &str) {
        if self.diagnostics.len() == MAX_PENDING {
            self.diagnostics.remove(0);
        }
        self.diagnostics.retain(|entry| entry.1 != statement);
        self.diagnostics.push((code, statement.to_owned()));
    }
}
