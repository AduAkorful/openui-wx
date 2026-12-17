import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import {
  createLibrary, createStore, createStreamingParser, defineComponent, evaluate, evaluateRoot,
  markReactive,
} from "@openuidev/lang-core";
import * as z from "zod/v4";

const directory = process.argv[2];
if (!directory) throw new Error("Pass the pinned fixture directory.");
const spec = JSON.parse(readFileSync(join(directory, "library.json"), "utf8"));
const library = createLibrary({
  root: spec.root,
  components: Object.entries(spec.components).map(([name, { signature, description }]) => {
    const bindingNames = new Set([...signature.matchAll(/(\w+)\??: \$binding</g)].map((m) => m[1]));
    const props = Object.keys(spec.schema.$defs[name].properties ?? {}).map((key) => {
      const prop = z.any();
      if (bindingNames.has(key)) markReactive(prop);
      return [key, prop];
    });
    return defineComponent({ name, description, props: z.object(Object.fromEntries(props)), component: null });
  }),
});

function summarize(value) {
  if (value == null || typeof value !== "object") return value ?? null;
  if (Array.isArray(value)) return value.map(summarize);
  if (value.type === "element") {
    const props = Object.entries(value.props)
      .map(([key, prop]) => [key, summarize(prop)])
      .filter(([, prop]) => prop !== null);
    return { type: value.typeName, props: Object.fromEntries(props) };
  }
  if (value.__reactive === "assign") return { $binding: value.target };
  if (Array.isArray(value.steps)) throw new Error("Streaming root oracle does not normalize action plans.");
  return Object.fromEntries(Object.entries(value).map(([key, prop]) => [key, summarize(prop)]));
}

function sequence(chunks) {
  const parser = createStreamingParser(spec.schema, spec.root);
  const store = createStore();
  const snapshot = (final) => {
    const parsed = parser.getResult(final);
    if (parsed == null) return null;
    store.initialize(parsed.stateDeclarations ?? {}, {});
    const ctx = {
      getState: (name) => store.get(name) ?? null,
      resolveRef: (name) => {
        const query = parsed.queryStatements.find((entry) => entry.statementId === name);
        if (query) return query.defaultsAST ? evaluate(query.defaultsAST, ctx) : null;
        return parsed.mutationStatements.some((entry) => entry.statementId === name)
          ? { status: "idle", data: null, error: null } : null;
      },
    };
    return summarize(evaluateRoot(parsed, { ctx, library, store, errors: [] }));
  };
  const prefixes = chunks.map((chunk) => {
    parser.push(chunk, false);
    return snapshot(false);
  });
  parser.push("", true);
  return { chunks, prefixes, final: snapshot(true) };
}

const streaming = join(directory, "streaming");
const cases = {};
for (const entry of readdirSync(streaming, { withFileTypes: true }).sort((a, b) => a.name.localeCompare(b.name))) {
  if (!entry.isDirectory()) continue;
  const chunks = JSON.parse(readFileSync(join(streaming, entry.name, "chunks.json"), "utf8"));
  cases[entry.name] = { original: sequence(chunks), scalar: sequence(Array.from(chunks.join(""))) };
}
// This project-owned case adds Unicode coverage without changing the pinned corpus.
const unicode = 'root = Stack([Text(message)])\nmessage = "café · 漢字 · é · 👩🏽‍💻 · שלום"\n';
const scalars = Array.from(unicode);
const everySplit = {};
for (let cut = 1; cut < scalars.length; cut++) {
  everySplit[`split-${cut}`] = sequence([scalars.slice(0, cut).join(""), scalars.slice(cut).join("")]);
}
cases["local-unicode"] = { scalar: sequence(scalars), ...everySplit };
process.stdout.write(JSON.stringify(cases, null, 2) + "\n");
