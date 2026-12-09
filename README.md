# GDG CDMX Hackathon — Gemini Agent Assistant

A hackathon assistant built with Next.js and the Gemini API (`@google/genai`).
It answers questions about the event schedule, competition tracks, and team
status, and brainstorms project ideas — using Gemini function calling to query
live hackathon data.

## Features

- Chat UI with suggestion prompts
- `POST /api/chat` route running a Gemini agent loop
- Function-calling tools: `get_event_schedule`, `get_hackathon_tracks`,
  `get_team_status`, `suggest_project_ideas`
- Graceful fallback message when `GEMINI_API_KEY` is not set

## Getting started

```bash
npm install
cp .env.local.example .env.local   # add your GEMINI_API_KEY
npm run dev
```

Open http://localhost:3000.

Get a free API key at https://aistudio.google.com/apikey

## Scripts

- `npm run dev` — dev server
- `npm run build` — production build
- `npm run lint` — ESLint
