import type { ExtensionAPI } from "@earendil-works/pi-coding-agent";

function emitStatus(state: string, msg: string) {
  const b64 = Buffer.from(msg, "utf8").toString("base64");
  process.stdout.write(`\x1b]7501;state=${state}:app=pi-myarc:msg=${b64}\x1b\\`);
}

export default function (pi: ExtensionAPI) {
  const label = process.env.MYARC_TASK || "pi";
  pi.on("agent_start", async () => {
    emitStatus("working", `${label} working`);
  });
  pi.on("agent_end", async () => {
    emitStatus("done", `${label} turn complete`);
  });
}
