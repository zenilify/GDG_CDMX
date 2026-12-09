import { GoogleGenAI, Type } from "@google/genai";
import type { FunctionDeclaration, Part, Tool } from "@google/genai";

const SCHEDULE = [
  { time: "09:00", event: "Registration & breakfast" },
  { time: "10:00", event: "Opening ceremony & theme reveal" },
  { time: "10:30", event: "Hacking begins" },
  { time: "13:00", event: "Lunch & mentoring session" },
  { time: "18:00", event: "Dinner" },
  { time: "22:00", event: "Check-in point 1" },
  { time: "09:00 (+1)", event: "Hacking ends — submissions due" },
  { time: "10:00 (+1)", event: "Demos & judging" },
  { time: "12:00 (+1)", event: "Awards & closing" },
];

const TRACKS = [
  {
    name: "AI for Good",
    description: "Use Gemini or other AI to solve a social or community problem.",
    prize: "1st place",
  },
  {
    name: "Developer Tools",
    description: "Build something that makes other developers' lives easier.",
    prize: "Best tooling",
  },
  {
    name: "Open Web",
    description: "Privacy-respecting, open standards, no lock-in.",
    prize: "Best open source",
  },
];

const TEAMS: Record<string, { members: string[]; progress: string }> = {
  "team alpha": { members: ["Ana", "Luis", "Marta"], progress: "Prototyping the UI" },
  "team beta": { members: ["Diego", "Sofía"], progress: "Researching Gemini API limits" },
  "team gamma": { members: ["Erick", "Paola", "Jon"], progress: "Scaffolding the agent" },
};

const SYSTEM_PROMPT = `You are the GDG CDMX Hackathon assistant — a friendly helper for teams competing in the hackathon.

You can answer questions about the event schedule, tracks and prizes, team status, and help teams brainstorm project ideas.

Rules:
- Be concise and practical. Hackathon time is short.
- When asked about schedules, tracks, or team status, ALWAYS use the available tools to get fresh data instead of guessing.
- When brainstorming, ask at most one clarifying question, then propose 2-3 concrete ideas that fit a ~24h build.
- Encourage use of Gemini API where it fits — this is a Google event.`;

type Content = { role: string; parts: { text?: string }[] };

const functionDeclarations: FunctionDeclaration[] = [
  {
    name: "get_event_schedule",
    description: "Get the hackathon schedule for the event.",
    parameters: {
      type: Type.OBJECT,
      properties: {},
    },
  },
  {
    name: "get_hackathon_tracks",
    description: "Get the competition tracks and prizes.",
    parameters: {
      type: Type.OBJECT,
      properties: {},
    },
  },
  {
    name: "get_team_status",
    description: "Get the current status of a hackathon team.",
    parameters: {
      type: Type.OBJECT,
      properties: {
        team_name: {
          type: Type.STRING,
          description: "The team name, e.g. 'Team Alpha'.",
        },
      },
      required: ["team_name"],
    },
  },
  {
    name: "suggest_project_ideas",
    description: "Suggest hackathon project ideas given the team's skills and constraints.",
    parameters: {
      type: Type.OBJECT,
      properties: {
        skills: {
          type: Type.STRING,
          description: "Comma-separated list of the team's skills or interests.",
        },
        hours_available: {
          type: Type.NUMBER,
          description: "Hours the team has left to build.",
        },
      },
      required: ["skills"],
    },
  },
];

function runTool(name: string, args: Record<string, unknown>): unknown {
  switch (name) {
    case "get_event_schedule":
      return { schedule: SCHEDULE };
    case "get_hackathon_tracks":
      return { tracks: TRACKS };
    case "get_team_status": {
      const key = String(args.team_name ?? "").toLowerCase();
      const team = TEAMS[key];
      return team
        ? { team: args.team_name, ...team }
        : { error: `No team named '${args.team_name}' found. Known teams: ${Object.keys(TEAMS).join(", ")}.` };
    }
    case "suggest_project_ideas":
      return {
        ideas: [
          `A Gemini-powered assistant for ${String(args.skills ?? "developers")} that fits in a ${args.hours_available ?? 24}h build.`,
          "A small agent that chains 2-3 Gemini tools to automate a repetitive task.",
          "A web app with a Gemini function-calling backend and a polished demo flow.",
        ],
        tip: "Pick the idea with the simplest demo path — judges reward working demos over scope.",
      };
    default:
      return { error: `Unknown tool: ${name}` };
  }
}

const FALLBACK_REPLY = `Hi! I'm the GDG CDMX hackathon assistant, but the Gemini API key isn't configured yet.

To enable me, copy \`.env.local.example\` to \`.env.local\` and add your \`GEMINI_API_KEY\` (get one at https://aistudio.google.com/apikey), then restart the dev server.

Meanwhile, I can still tell you: hacking runs ~24h, submissions are due the next morning, and the tracks are AI for Good, Developer Tools, and Open Web.`;

export async function runAgent(messages: Content[]): Promise<string> {
  const apiKey = process.env.GEMINI_API_KEY;
  if (!apiKey) return FALLBACK_REPLY;

  const ai = new GoogleGenAI({ apiKey });
  const contents: { role: string; parts: Part[] }[] = messages.map((m) => ({
    role: m.role === "assistant" ? "model" : "user",
    parts: m.parts,
  }));

  const tools: Tool[] = [{ functionDeclarations }];

  for (let i = 0; i < 5; i++) {
    const response = await ai.models.generateContent({
      model: "gemini-2.5-flash",
      contents,
      config: {
        systemInstruction: SYSTEM_PROMPT,
        tools,
      },
    });

    const candidate = response.candidates?.[0];
    const parts = candidate?.content?.parts ?? [];
    const functionCalls = parts.filter((p) => p.functionCall);

    if (functionCalls.length === 0) {
      return parts.map((p) => p.text ?? "").join("") || "(no response)";
    }

    contents.push({ role: "model", parts });
    const responseParts = functionCalls.map((p) => {
      const call = p.functionCall!;
      const result = runTool(call.name ?? "", (call.args ?? {}) as Record<string, unknown>);
      return {
        functionResponse: {
          name: call.name,
          response: { result },
        },
      };
    });
    contents.push({ role: "user", parts: responseParts });
  }

  return "I hit the tool-call limit for this question — try rephrasing or asking something simpler.";
}
