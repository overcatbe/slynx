# AIcoveSX: getting started with AI on your own computer

AIcoveSX is slynx's AI program. You chat with AI personas, they can look things up on the web,
paint pictures, read their answers aloud and work with your files, and all of it runs on your own
computer: nothing goes to a cloud, no account, no subscription.

This guide has two parts. **Part one** is for you if you've never run an AI yourself: what a model
is, what a server is, why there are several of them, and your first chat, step by step. **Part two**
goes further: choosing models, every setting, pictures, voices, listening, search, other machines,
and what each persona may do.

Once slynx is installed, AIcoveSX runs on any X11 desktop (Xfce, KDE Plasma on X11, whatever you
use), not only on the slynx desktop.

# Part one: new to this

## What a model is

A model is one big file, a few gigabytes, that holds everything the AI "knows" and how it writes.
It isn't a program: on its own it does nothing. You download it once and keep it, like a photo or a
film.

The files we use end in **.gguf**, the format llama.cpp reads (more on llama.cpp below). You'll see
names like `gemma-3-12b-it-Q4_K_M.gguf`. Read them like this:

- **12b**: 12 billion parameters, the model's size. Bigger is cleverer, but needs more memory and
  is slower. 4b is small, 12b to 32b is the middle, 70b and up is big.
- **it** (or instruct, chat): made for talking. Take these; a "base" model only continues text.
- **Q4_K_M**: how strongly the file was packed (quantised). The number is roughly how many bits each
  parameter keeps: Q8 is nearly the original, Q6 and Q5 are very close to it, Q4 is the usual
  choice and still good, below Q4 it starts to get noticeably worse. Lower means a smaller file.

**Will it fit?** The model has to fit into your graphics card's memory (VRAM), plus a little room
for the conversation itself. A rule of thumb: the file's size plus 1 to 3 GB. A 7 GB file wants
about 8 to 10 GB. If it doesn't fit, it still runs, but partly on the processor, and that is much
slower. Without a graphics card everything runs on the processor and in your normal memory: it
works, just slowly, so stay with small models there.

## Where models come from

Almost all of them are on **Hugging Face** (https://huggingface.co), the big library of open
models, free to download. You don't have to go there yourself: slynxsys has a **Find models**
window that searches Hugging Face for you and downloads what you tick (see "Your first model"
below).

Every model has a licence, written on its Hugging Face page. Most allow personal use freely, some
forbid commercial use. Have a look before you use one for work.

**First picks** (December 2026; all free to use, Apache 2.0 licence; sizes for Q4_K_M):

- **A small machine** (8 GB on the graphics card, or a laptop with 16 GB of memory):
  **Qwen3.5 9B** (5.7 GB, also sees pictures):
  https://huggingface.co/unsloth/Qwen3.5-9B-GGUF, or **Gemma 4 12B** (7.1 GB, also sees
  pictures): https://huggingface.co/unsloth/gemma-4-12b-it-GGUF. Without a graphics card:
  **Gemma 4 E4B** (5 GB): https://huggingface.co/unsloth/gemma-4-E4B-it-GGUF
- **A medium machine** (16 to 24 GB): **Gemma 4 26B-A4B** (17 GB, fast, because it only uses about
  4 of its 26 billion parameters for every word; also sees pictures):
  https://huggingface.co/unsloth/gemma-4-26B-A4B-it-GGUF, or **gpt-oss 20B** (12 GB, text only):
  https://huggingface.co/ggml-org/gpt-oss-20b-GGUF
- **A big machine** (32 GB and more, or an AMD processor that shares a lot of memory with its
  graphics, like the Ryzen AI Max): **Gemma 4 31B** (18 GB as Q4_K_M, 25 GB as Q6_K; also sees
  pictures): https://huggingface.co/unsloth/gemma-4-31B-it-GGUF. With 96 GB or more:
  **gpt-oss 120B** (63 GB, text only): https://huggingface.co/ggml-org/gpt-oss-120b-GGUF

All of these can use tools, so they work with Web and with your files. New models come out every
few weeks: the Find models window shows what's popular right now.

## What a server is, and why you need one

A model file can't answer you by itself: a program has to load it into memory and do the work. That
program is the **server**. It loads one model, then waits. AIcoveSX sends it your message, it
writes the answer back, word by word.

"Server" sounds like the internet, but here it only means "a program that waits for questions". It
runs on your own computer and only listens to your own computer (127.0.0.1): nobody else can reach
it. You never start it by hand: slynxsys and AIcoveSX start it when it's needed and stop it when
nobody has used it for a while (10 minutes as it comes).

## Why there are several

Every kind of work needs its own specialist, and each one is its own server with its own model:

- **Chat**, the one you need: **llama.cpp** runs the language model that talks to you.
  https://github.com/ggml-org/llama.cpp
- **Pictures**, if you want them: **stable-diffusion.cpp** paints from a description, with picture
  models like Z-Image, Qwen-Image or FLUX.2. https://github.com/leejet/stable-diffusion.cpp
- **Voice**, if you want it: **Fish Audio S2 Pro**, run by llama.cpp too, reads answers aloud in a
  voice of your choice, with laughing, whispering and sighing where the text asks for it.
  How to set it up has its own guide: [Voices](voices.md).
- **Listen**, if you want it: **whisper.cpp** turns what you say into text, so you can talk
  instead of typing. https://github.com/ggml-org/whisper.cpp
- **Search**, if you want it: **SearXNG** searches the web for the persona, your own search engine
  on your own computer, without a search company in between. https://docs.searxng.org

Only the chat is needed. Everything else is optional: set up what you want, when you want it.

All of them want memory. On a big machine they can all stay loaded together. On a smaller one
slynx takes turns by itself: while a picture is painted, the chat model steps aside, and it comes
back as soon as the picture is done. You don't have to do anything for that (Part two:
"Sharing the graphics card").

## Why these, and not others

- **No Python, no Docker, no cloud.** llama.cpp, stable-diffusion.cpp and whisper.cpp are plain C
  and C++ programs: you build them once, and they run. They work on AMD, NVIDIA and Intel graphics,
  and on the processor alone. (SearXNG is the one exception: it's Python, but it's optional.)
- **One program for chat and voice.** llama.cpp runs both, so a better voice model one day is a new
  file, not a new program.
- **Everything stays yours.** Models are files in a folder you choose, personas are plain text
  files, chats are files in their own folders. Nothing is locked into a database or an account.

## Building llama.cpp

slynx doesn't ship the AI programs themselves: you build them from their own sources, which takes a
few minutes. For llama.cpp:

```
git clone https://github.com/ggml-org/llama.cpp
cd llama.cpp
cmake -B build -DGGML_VULKAN=ON
cmake --build build --config Release -j 8
```

That's for AMD and Intel graphics (Vulkan). With an NVIDIA card write `-DGGML_CUDA=ON` instead,
with no graphics card leave that part out. What your card needs installed for the build is in
llama.cpp's own guide: https://github.com/ggml-org/llama.cpp/blob/master/docs/build.md

If you want the voice too, build llama.cpp the way the [Voices](voices.md) guide says instead: with
slynx's small patch, on one fixed version. That build runs chat models just the same.

slynx finds llama-server by itself in the usual places (`~/src/llama.cpp`, `~/llama.cpp`, or your
PATH). If it doesn't, choose it in slynxsys → AI → Chat, under the list: it's `build/bin/llama-server`
inside your llama.cpp folder.

## Your first model

1. Open **slynxsys → AI → Chat** and press **Find models…**.
2. Type a name into the search, for example the name of one of the first picks above. The most
   downloaded come first.
3. Click a model: its files show with their sizes. Tick one file (Q4_K_M is a good start) and press
   **Download**. It goes into your models folder (`~/models` as it comes). The downloads show above
   your models: pause, resume or cancel each, or all of them. A broken connection is tried again
   by itself; after a reboot, Resume goes on where it stopped.
   Each file is checked once it's there; if one says "damaged", Resume loads it again.
4. When it's done, the file shows in the list. Press **+** (Add as a model): a window opens with
   its name and settings. Tick **The model's own chat template (Jinja)**: without it the model
   can't search the web, use your files or think first. The rest can stay as it is; press Save.
5. Press **▶** to start it. The line at the top says when it runs.

A file can also be started as it is with ▶, without +. With + it gets a name and keeps its
settings, and personas can choose it.

## Your first chat

1. Open **AIcoveSX** (in the menu, or `aicovesx` in a terminal).
2. On the left are the personas. slynx comes with three: **Buddy**, **Balthazar** and **Scotty**.
   Click Buddy.
3. At the top, choose your model in the dropdown and press **Start**, if it isn't running yet.
4. Type into the field at the bottom and press **Enter**. The answer comes word by word.
   **Shift+Enter** makes a new line, **Escape** stops an answer.

That's it: you're talking to an AI that runs on your own computer.

## A persona of your own

A persona is who the AI is in a chat: its name, its face, its character, what it knows about you.

1. In AIcoveSX press **+ New** and **New persona…**, and give it a name.
2. Its window opens. The important parts:
   - **Name and picture**: its name and its face.
   - **Prompt**: who it is, in your own words. "You are a calm Slackware admin who explains things
     step by step and gives the exact commands." Write as much as you like.
   - **Modes**: one persona for several things. Each mode is a prompt of its own that comes after the
     main one. You choose one, or none, with **Mode** under the field, for each chat.
   - **Memory**: what it should always remember, one thing a line. **About me** is about you
     ("I use Slackware-current on a laptop"), **World** is about its world, **Style and rules** is
     how it should write ("Short answers. No emojis.").
   - **Model**: which model it likes to run on.
3. Press **Save**. Everything a persona is lives in its own folder as plain text files, so you can
   also change it by hand: `~/AIcoveSX/personas/<its name>/`.

## The switches under the field

- **Web/links**: the persona may use the web. Post a link and it's opened and read before the answer,
  localhost and your own network too. Beyond that the persona decides: it searches (that needs Search),
  opens pages and follows the links in them, as often as it takes. Grey lines in the chat show where it
  went, and why a page didn't open. A model that can't call tools reads your links too; with no link
  in it, your message is searched first.
  It reads words only: no pictures, no PDFs, and little on pages that need JavaScript. Off: nothing
  goes to the web.
- **Pictures**: every answer gets a picture (needs Pictures).
- **Voice**: every answer is read aloud (needs the voice).
- **Thinking**: the model thinks before it answers. Slower, but better for hard questions. Only
  models that can think use it; what it thought is folded above the answer (▸ Thinking), open it
  to read along.
- **Length** and **Style**: short, medium or long answers; factual, creative or story.

Each switch counts for the messages you send while it's on: switch Pictures on for one message and
off again, and only that answer gets a picture.

## Try it: five examples

Copy these as they are.

**1. A plain question.** Any model, nothing switched on:

```
Explain in three short sentences what a GGUF file is.
```

**2. With the web** (Web/links on, Search set up):

```
What's new in the Linux kernel this week? Give me the three most important points.
```

**3. With your files.** In the persona's window choose **Files: May read files**, press
**File access…** and add `/etc` as a folder it may read, then Save. Then:

```
Read /etc/fstab and explain each line to me: what it mounts, where, and with which options.
```

The persona can only read the folders you allow there, never your keys, passwords, browser data or
anything like them, and it can't run commands. A persona allowed to write asks you before every
single change.

**4. With a picture** (Pictures on, Pictures set up):

```
Describe a lighthouse on a cliff in a storm at night, the light cutting through the rain.
```

**5. With a voice** (Voice on, the voice set up, and in the persona's window under Voice: Sound
tags on). Ask the persona to say exactly this:

```
[shouting] Where were you?! [angry] Three hours! Three hours I sat here staring at that door!

[voice breaking, on the verge of tears] I thought something happened to you. [sobbing] I called the hospitals. All of them.

[exhausted] [sigh] Don't. Don't you dare say it was traffic.

[pause]

[whisper] Come here. [low voice] Just... come here.

[chuckling through tears] You idiot. [laughing] You absolute idiot, you brought me flowers?

[excited] Oh my god, these are the ones from the market! [delight] You remembered!

[as if confiding a secret] I was going to stay mad at you all night, you know.

[teasing, playful] Lucky for you, I'm terrible at it.
```

# Part two: going further

## Choosing models

- **Size against speed.** On the graphics card, a model that fits completely is fast; one that
  spills over to the processor gets much slower with every gigabyte that doesn't fit. A smaller
  model that fits usually beats a bigger one that doesn't.
- **The packing (quant).** Q4_K_M is the usual balance. With memory to spare, Q5_K_M or Q6_K are a
  little better; Q8_0 is close to the original and twice the size of Q4. Below Q4 (Q3, Q2) only
  when nothing else fits.
- **Mixture of experts (MoE).** Some models, named like `30B-A3B`, are big but only use a small part
  (here 3b) for every word. They need the memory of the big number but run at the speed of the
  small one: good on machines with lots of memory and a modest card, or on the processor.
- **Models that see.** Some models can look at pictures you send. They need a second, small file,
  the **mmproj** (their "eyes"), from the same Hugging Face page. In slynxsys they're marked with 👁,
  and a model's settings have **Eyes** to choose it.
- **Tools.** For Web and file access the model has to be able to call tools (function calling).
  Newer models from the big families can. In the model's settings tick **The model's own chat
  template (Jinja)**: tools and thinking need it.

## A model's settings

slynxsys → AI → Chat, ⚙ on a model:

- **Model file** and **Eyes**: the GGUF and, for a model that sees, its mmproj.
- **Context**: how much of the conversation the model can keep in mind at once, in tokens (a token
  is about three quarters of a word). More context needs more memory. 8192 is enough for short
  chats, 32768 is comfortable; when a chat grows past it, AIcoveSX sums up the older part by itself
  (Story so far, below).
- **GPU layers**: how much of the model goes onto the graphics card. **all** puts everything there,
  **auto** lets llama.cpp decide, a number puts that many layers there and the rest on the
  processor, for a model a little too big for the card.
- **KV cache, keys** and **values**: how the conversation's memory is stored. q8_0 halves its size
  at almost no cost, which leaves room for more context.
- **Flash attention**: faster and needs less memory on most cards. As it comes llama-server
  decides; switch it off only when a model has trouble with it.
- **Parallel**, **Threads**, **Batch**, **Micro-batch**: for fine tuning; empty means llama.cpp's
  own choice.
- **Keep it in memory**: the model is never swapped out.
- **Other options**: anything else, written as on llama-server's command line.

The settings that shape the answers (**Temperature**, **Repeat penalty**, **Seed** and the others)
can be set for the model there and, separately, for every persona in its window under **Chat
settings**, for all models or for one model only. A persona's settings win over the model's.

## Sharing the graphics card

slynxsys → AI → **Defaults** → **Models on this machine**:

- **Auto**: slynx measures your graphics memory (AMD, also the ones that share the computer's
  memory; NVIDIA; or the normal memory without a card), learns how much each server really takes,
  and keeps them together while they fit. When the next one doesn't fit, what isn't needed right
  now steps aside, the helpers first, the chat model last, and the chat model comes straight back
  afterwards. A server that's busy painting or speaking is never cut off.
- **Always together**: nothing is ever stopped for another.
- **One at a time**: only one runs, the others wait.

slynx recommends one for your machine and shows how much memory is in use and what each server
takes. On the same page: which model and which helpers AIcoveSX takes when a persona doesn't name
its own, and after how many minutes what nobody uses stops (5, 10, 30, 60, or never).

## Pictures

You need stable-diffusion.cpp's `sd-server`, built like llama.cpp
(https://github.com/leejet/stable-diffusion.cpp), and a picture model.

A picture model is usually three files that belong together: the model itself, a VAE (turns the result
into a picture) and a text encoder (understands your words). They come from different places and
change often, so there's no Find models for them. stable-diffusion.cpp keeps a
[page for each model](https://github.com/leejet/stable-diffusion.cpp/tree/master/docs/models) it runs: which
files, and where they are.

Put them into `~/models/images`, or any folder you choose in slynxsys → AI → Pictures; folders called
`images` on a plugged-in drive count too. slynx knows three families by their file names: **Z-Image**,
**Qwen-Image** and **FLUX.2 dev**. A model shows up once all its files are there. For any other, start
your own server: slynx takes ComfyUI, AUTOMATIC1111 and Forge too.

Our suggestion to start with: Z-Image Turbo. It's fast, and it runs even on a small card.

The text encoder runs on the processor, so the picture model alone has the graphics card.

**A persona's own face.** A LoRA is a small add-on file that teaches the picture model one face or
one style. In the persona's window under **Pictures**: **Add LoRA…** and its trigger word. When the
persona is in a picture, it's painted with its own face. A LoRA belongs to one picture model family:
one made for Z-Image doesn't work with FLUX.2.

**In the chat**: switch **Pictures** on, and every answer gets one picture. The persona writes the image prompt
itself and knows what you asked for: "paint me a rock" gives you a rock. A model that can't call tools can't paint
in the chat.

Every picture's description is kept: click the icon at its corner for the picture window, change
the description, and paint it again.

## Voice

Everything about voices is in its own guide: [Voices](voices.md).

## Listen

Build whisper.cpp (https://github.com/ggml-org/whisper.cpp) and put one of
[its models](https://huggingface.co/ggerganov/whisper.cpp) into its `models` folder: one file each, small ones are
fast, bigger ones hear better. slynxsys → AI → **Listen** finds `whisper-server` and the models by
itself. In AIcoveSX, hold the microphone button, talk, let go: your words land in the field, and you
send them when they're right.

## Search

Install SearXNG as its own guide shows (https://docs.searxng.org). slynxsys → AI → **Search** finds
it in the usual places (`~/searxng`, `~/src/searxng`, or where SearXNG's install script puts it).
One thing has to be switched on in its `settings.yml`: **json** in `search: formats:`, because
that's how AIcoveSX asks it. The page tells you when it's missing.

## Other machines

A model can run on another computer: a stronger desktop in the next room, a server in the
basement. slynxsys → AI → **Machines** lists every Host in your `~/.ssh/config`; **+** takes one
into use. Your own computer (localhost, its own name) isn't one of them: what it has is there anyway.
slynx (or AIcove) has to be installed on the other one. Its models then show in Chat, its helpers in
Pictures, Voice, Listen and Search, marked with its name, and you choose them like your own. slynx
reaches them through ssh, so nothing new has to be opened on the network.

## What a persona may do

Nothing, until you allow it. In its window:

- **Files**: no access, read (only what **File access…** allows), or read and write (it asks you
  before every single change). File access is one list for all personas. Some things are never
  allowed, whatever the list says: keys, passwords, browser data, shell histories and the like.
- **Machines**: which computers it may reach, this one and the Hosts in `~/.ssh/config`. It looks
  there; commands only if you allow them, and then each one only after your yes.

Everything it does with files is written to `~/.local/state/aicovesx/access.log` (the paths only,
never the contents).

## What all personas read

Besides its own prompt a persona reads a few sentences from AIcoveSX: the line above its memories, what it may
do with your files, how it treats your fiction. They're all in
`~/AIcoveSX/persona-settings.txt` (the button **persona-settings.txt** above its prompt opens it). Change one, and
it counts from the next message; leave nothing after the colon, and nothing is sent; delete a line, and the
original comes back.

## What it remembers, and where

- **Answer again** (the icon under an answer): the answer before is kept, with its picture. ◀ 2/3 ▶ under the last
  answer shows the others; write on, and the one shown is the one that counts.
- **Memory** (persona window): **About me**, **World**, **Style and rules**. It knows these in every
  chat.
- **Story so far** (each chat, folded at the top): when a chat grows longer than the model's
  context, its oldest messages are summed up, and the persona gets the summary instead. Open it to
  read, edit or drop it; ◀ ▶ show the summaries before. Right-click any message → **Add to this
  chat's story** puts its words in by hand. What should hold in every chat goes into Memory instead.
- **Knowledge** (the knowledge button): files it works from: texts, Markdown, PDF, EPUB, Word.
  Small ones it reads completely; for big ones (books) it searches in them when it needs to.

## Every answer remembers how it was made

Each chat is one folder with a `chat.json` and its pictures and sounds. Every answer keeps which
switches were on, what was searched, the description of its picture, and its sound with the voice,
the seed and the settings. Click **✎** under an answer: **Answer**, **Thinking**, **Voice** and
**Picture**, to read, change, speak again, paint again, or save the sound or picture where you want
it.

## Jobs

A persona can do tasks on its own: daily, weekly, hourly or once. A news summary every morning, a
look at a log every hour. Each run is a chat of its own, and you get a notification when it's
done. The clock button at the top of AIcoveSX shows the chosen persona's jobs: **+ New job**.

## Writing

**Stories, chapter by chapter**: longer texts as projects of chapters, with a persona that reads
along and talks about them, and a memory of what happened in each chapter. Exported as Markdown,
text, HTML, EPUB or Word.

## Passing a persona on

**+ New** → **Export…** makes one zip of a persona; **Import…** brings one in. You tick what goes
along. An imported persona arrives with no rights at all: no files, no machines, its jobs paused.

## Where everything lives

- `~/AIcoveSX/personas/<persona>/`: everything of one persona: `persona.txt` (its prompt and
  settings), `modes/`, `memory/`, `knowledge/`, `looks/`, `loras/`, `voices/`, `jobs/`, `chats/`.
- `~/.config/slynx/models/`: your models' settings, one file each.
- `~/.config/slynx/ai`: the AI settings of slynxsys.
- `~/models`: the model files (as it comes; choose another folder in slynxsys → AI → Chat).
- `~/.cache/slynx/llama-server.log`: what the running chat server says. The first place to look
  when a model doesn't start.

## When something doesn't work

- **The model doesn't start.** Look at `~/.cache/slynx/llama-server.log`. Usually it's memory: try
  a smaller quant, a smaller Context, or fewer GPU layers. A brand new model may need a newer
  llama.cpp: update and build it again.
- **Answers are very slow.** The model doesn't fit on the card and runs partly on the processor.
  Take a smaller one, or a smaller quant.
- **Files do nothing, or Web/links only searches for your own words.** The model can't
  call tools: tick **The model's own chat template (Jinja)** in its settings, or take a newer model.
- **The strip at the bottom of AIcoveSX** shows what's happening: starting, stopping, searching,
  painting, speaking, and every error. Drag over lines and press Ctrl+C to copy them.
