# Voices: talking personas, how to set them up, and why we chose what we chose

Since 0.4.0 the personas in AIcoveSX can talk to you, with real emotion in their voice. This page
explains what you need to install, how to make a voice of your own, and where all the settings live.
Follow it top to bottom and you'll have a talking persona at the end.

## AIcoveSX stays part of slynx

There won't be a standalone AIcoveSX. It leans on the rest of slynx: slynxsys sets up and starts the
AI servers, slynxvoice makes the voices, millerSX picks the files. So install slynx as a whole and
simply use the parts you want. You don't have to switch to the slynx desktop for that: once slynx is
installed, AIcoveSX and the other slynx programs run on any X11 desktop, Xfce, KDE Plasma on X11,
whatever you use, and they show up in its menu with their own icons. slynx itself is on the
[releases page](https://github.com/overcatbe/slynx/releases).

## Why Fish Audio S2 Pro, and why llama.cpp

We tried several voice models and listened to them side by side, the same text, the same voice.
S2 Pro won clearly, and the reason is emotion. The persona writes cues into its answers, like
`[laughing]`, `[whisper]`, `[shouting]` or `[sigh]`, right where they belong in a sentence (slynx tells
every persona that speaks with S2 Pro how to use them), and S2 Pro actually laughs, whispers or
shouts there. In slynxvoice you can write them yourself, to try a voice. The other models we tried
either ignored such cues or read them out loud as words. S2 Pro also copies a voice from a short clip of 5 to 30 seconds. No training, no waiting.

It runs on [llama.cpp](https://github.com/ggml-org/llama.cpp), the same program that already runs
your chat models. That means no Python, no separate voice program, and it works on AMD, NVIDIA or
just the processor. If a better voice model comes along later, it's a new file, not a new program.

S2 Pro is Fish Audio's model, and its licence allows personal, non-commercial use only. Please
[read it](https://huggingface.co/fishaudio/s2-pro/blob/main/LICENSE.md) before you start.

## Step 1: llama.cpp with slynx's patch

llama.cpp can run S2 Pro as it comes, but then it always uses the same fixed settings, and the voice
sounds a little flat. slynx ships a small patch so that the settings you choose for a voice actually
reach the model. The patch was made for one particular version of llama.cpp, so check out exactly
that version:

    git clone https://github.com/ggml-org/llama.cpp
    cd llama.cpp
    git checkout 6790357d
    git apply /usr/share/slynx/llama/common.patch
    git apply /usr/share/slynx/llama/s2-pro.patch
    cmake -B build -DGGML_VULKAN=ON
    cmake --build build --config Release -j 8

That's for AMD and Intel graphics. With an NVIDIA card, write `-DGGML_CUDA=ON` instead. With no
graphics card at all, leave that part out. What your card needs installed for the build is in
llama.cpp's own [build guide](https://github.com/ggml-org/llama.cpp/blob/master/docs/build.md).
If you built slynx yourself instead of installing a package, the two patch files are in
/usr/local/share/slynx/llama/ rather than /usr/share/slynx/llama/.

## Step 2: the voice model

Open slynxsys, go to AI and then Voice, and press Download. It fetches the two files of S2 Pro,
5.9 GB together, from [ggml-org/s2-pro-GGUF](https://huggingface.co/ggml-org/s2-pro-GGUF) on Hugging
Face. slynx usually finds your llama-server by itself. If it doesn't, choose it on the same page:
it's the file build/bin/llama-server inside your llama.cpp folder.

## Step 3: a voice of your own

Open slynxvoice. Either record yourself with the Record button, or load a clip with Other clip. The
clip should be 5 to 30 seconds of one person speaking, clear, with no music behind it. Next to it
you need the exact words that are said in the clip. If you've set up speech recognition (slynxsys,
AI, Listen, which uses [whisper.cpp](https://github.com/ggml-org/whisper.cpp)), the Listen button
writes them in for you. Then type any text, press Generate, try the settings in the table until you
like it, and save it with Save as.

A tip from our own testing: a clean clip with its exact words makes a much bigger difference than
any setting in the table. And when you hear a take you really love, press Keep this seed, and the
voice keeps sounding like that.

## Step 4: let a persona speak

In AIcoveSX, open the persona's window, go to Voice, press + New and choose From slynxvoice. Pick
your voice and save. Then switch Voice on under the chat field, and its answers are read out loud.

## Where all the settings live

- **slynxsys, AI, Voice:** the voice server, the folder for voice models, and how soon an unused
  voice stops.
- **slynxsys, AI, Defaults:** which voice server AIcoveSX uses, and "Models on this machine". The
  chat model, the picture server and the voice stay loaded together as long as they fit in your
  graphics card's memory. If they don't, they take turns by themselves, and slynx recommends the
  right choice for your machine.
- **slynxvoice:** everything about one voice, like its seed, how daring it speaks, its speed, its
  loudness and Denoise. It's all kept with the voice, separately for each voice model.
- **AIcoveSX:** which voice a persona has, and under the chat field whether answers are read
  aloud, decided for each message.

More background is in slynx's documentation (slynxsys, Documentation, Programs, slynxvoice).
