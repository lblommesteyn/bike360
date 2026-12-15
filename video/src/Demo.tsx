import React from "react";
import {Sequence, Series, staticFile, useVideoConfig} from "remotion";
import {Audio} from "@remotion/media";

import {AB, Arch, Boot, Build, Crash, HandClip, Hook, Kill, Outro, Radar, Storm, Title, Trace} from "./scenes";

export type DemoProps = {
  scratchVoice: boolean;
  shotHardware: string;
  shotCrash: string;
};

/** Scratch narration (macOS say) for timing; replace with your own voice. */
const VO: React.FC<{k: string; on: boolean}> = ({k, on}) =>
  on ? (
    <Sequence from={10} name={`voice: ${k}`}>
      <Audio src={staticFile(`vo/${k}.wav`)} />
    </Sequence>
  ) : null;

export const Demo: React.FC<DemoProps> = ({scratchVoice}) => {
  const {fps} = useVideoConfig();
  return (
    <>
    {!scratchVoice && <Audio src={staticFile("audio/mix.wav")} />}
    <Series>
      <Series.Sequence name="Hook" durationInFrames={Math.round(17.5 * fps)}>
        <Hook />
        <VO k="hook" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Title" durationInFrames={Math.round(9 * fps)}>
        <Title />
        <VO k="title" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="The build" durationInFrames={Math.round(20.5 * fps)}>
        <Build />
        <VO k="build" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Real hardware clip" durationInFrames={Math.round(5.9 * fps)}>
        <HandClip />
        <VO k="hwA" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Radar" durationInFrames={Math.round(13 * fps)}>
        <Radar />
        <VO k="radar" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Architecture" durationInFrames={Math.round(14.5 * fps)}>
        <Arch />
        <VO k="arch" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Crash and freeze" durationInFrames={Math.round(16 * fps)}>
        <Crash trim={1} crashAt={4.05} backAt={4.35} hangAt={12} replacedAt={14.4} />
        <VO k="crash" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="CPU storm" durationInFrames={Math.round(12 * fps)}>
        <Storm trim={1} alertAt={10.2} />
        <VO k="storm" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Isolation A/B" durationInFrames={Math.round(13 * fps)}>
        <AB />
        <VO k="ab" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Kernel trace" durationInFrames={Math.round(13.5 * fps)}>
        <Trace trim={1.5} />
        <VO k="trace" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Kill the safety core" durationInFrames={Math.round(10 * fps)}>
        <Kill />
        <VO k="kill" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Boot" durationInFrames={Math.round(13 * fps)}>
        <Boot />
        <VO k="boot" on={scratchVoice} />
      </Series.Sequence>
      <Series.Sequence name="Outro" durationInFrames={Math.round(9 * fps)}>
        <Outro />
        <VO k="outro" on={scratchVoice} />
      </Series.Sequence>
    </Series>
    </>
  );
};
