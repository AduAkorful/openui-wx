import { generateSystemPrompt } from "@openuidev/lang-core";
import { openuiLibrary, openuiPromptOptions } from "@openuidev/react-ui/genui-lib";

const library = openuiLibrary.toSpec();
const prompt = generateSystemPrompt({ library, promptOptions: openuiPromptOptions });
if (typeof prompt !== "string" || !prompt.includes(library.root)) {
  throw new Error("The exported library did not produce a system prompt for its root");
}
process.stdout.write(JSON.stringify(library, null, 2) + "\n");
