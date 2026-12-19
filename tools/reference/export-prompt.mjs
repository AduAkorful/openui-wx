import { generateSystemPrompt } from "@openuidev/lang-core";
import { openuiLibrary, openuiPromptOptions } from "@openuidev/react-ui/genui-lib";

// The Workbench sends this upstream system prompt, followed by its own native-preview notes.
const prompt = generateSystemPrompt({ library: openuiLibrary.toSpec(), promptOptions: openuiPromptOptions });
if (typeof prompt !== "string" || !prompt.includes("root = Stack(")) {
  throw new Error("The pinned library did not produce a system prompt");
}
process.stdout.write(prompt.endsWith("\n") ? prompt : prompt + "\n");
