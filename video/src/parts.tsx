import React from "react";
import {AbsoluteFill, Easing, interpolate, staticFile, useCurrentFrame, useVideoConfig} from "remotion";
import {Video} from "@remotion/media";
import {loadFont as loadInter} from "@remotion/google-fonts/Inter";
import {loadFont as loadGrotesk} from "@remotion/google-fonts/SpaceGrotesk";

export const inter = loadInter("normal", {weights: ["400", "500", "600", "700"], subsets: ["latin"]}).fontFamily;
export const grotesk = loadGrotesk("normal", {weights: ["500", "600", "700"], subsets: ["latin"]}).fontFamily;

export const C = {
  bg: "#e9ecff",
  bg2: "#dfe4ff",
  ink: "#12163a",
  soft: "#4a5080",
  blue: "#2f4cff",
  red: "#ff3b4e",
  amber: "#f5a300",
  night: "#0c0f2a",
};

const ease = Easing.bezier(0.16, 1, 0.3, 1);
const clamp = {extrapolateLeft: "clamp", extrapolateRight: "clamp"} as const;

/** 0 -> 1 over `dur` frames starting at `at`. */
export const useIn = (at = 0, dur = 18) => {
  const f = useCurrentFrame();
  return interpolate(f, [at, at + dur], [0, 1], {...clamp, easing: ease});
};

export const Bg: React.FC<{dark?: boolean}> = ({dark}) => (
  <AbsoluteFill
    style={{
      background: dark
        ? `radial-gradient(1200px 700px at 75% 20%, #1c2366 0%, ${C.night} 70%)`
        : `radial-gradient(1100px 700px at 80% 10%, #ffffff 0%, ${C.bg} 55%, ${C.bg2} 100%)`,
    }}
  />
);

/** Fades the whole scene in and out so cuts are soft. */
export const Scene: React.FC<{children: React.ReactNode; dark?: boolean}> = ({children, dark}) => {
  const f = useCurrentFrame();
  const {durationInFrames} = useVideoConfig();
  const o = interpolate(f, [0, 8, durationInFrames - 8, durationInFrames], [0, 1, 1, 0], clamp);
  return (
    <AbsoluteFill style={{opacity: o, fontFamily: inter, color: dark ? "#fff" : C.ink}}>
      <Bg dark={dark} />
      {children}
    </AbsoluteFill>
  );
};

/** Phone with a recorded dashboard take. Footage is 860x1864 (430x932 @2x). */
export const Phone: React.FC<{src: string; trimBefore: number; x?: number; h?: number; enter?: number}> = ({
  src,
  trimBefore,
  x = 250,
  h = 960,
  enter = 0,
}) => {
  const p = useIn(enter, 22);
  const w = (h * 860) / 1864;
  return (
    <div
      style={{
        position: "absolute",
        left: x,
        top: (1080 - h) / 2 - 12,
        width: w + 28,
        height: h + 28,
        padding: 14,
        borderRadius: 68,
        background: C.ink,
        boxShadow: "0 40px 80px rgba(18,22,58,.28), 0 8px 20px rgba(18,22,58,.18)",
        translate: `0px ${interpolate(p, [0, 1], [60, 0])}px`,
        opacity: p,
      }}
    >
      <div style={{width: w, height: h, borderRadius: 54, overflow: "hidden", background: C.bg}}>
        <Video src={staticFile(src)} trimBefore={trimBefore} muted objectFit="cover" style={{width: w, height: h}} />
      </div>
      <div style={{position: "absolute", left: 0, right: 0, bottom: -34, textAlign: "center", fontSize: 20, color: C.soft}}>
        Live QNX 8.0 dashboard, simulated traffic
      </div>
    </div>
  );
};

export const Kicker: React.FC<{children: React.ReactNode; color?: string; at?: number}> = ({children, color = C.blue, at = 4}) => {
  const p = useIn(at);
  return (
    <div style={{fontFamily: grotesk, fontWeight: 600, fontSize: 30, color, opacity: p, marginBottom: 18}}>{children}</div>
  );
};

export const Headline: React.FC<{children: React.ReactNode; at?: number; size?: number; color?: string}> = ({
  children,
  at = 6,
  size = 76,
  color,
}) => {
  const p = useIn(at, 22);
  return (
    <div
      style={{
        fontFamily: grotesk,
        fontWeight: 700,
        fontSize: size,
        lineHeight: 1.04,
        letterSpacing: -1.5,
        color,
        opacity: p,
        translate: `0px ${interpolate(p, [0, 1], [24, 0])}px`,
      }}
    >
      {children}
    </div>
  );
};

export const Line: React.FC<{children: React.ReactNode; at?: number; size?: number; color?: string}> = ({
  children,
  at = 14,
  size = 38,
  color = C.soft,
}) => {
  const p = useIn(at);
  return (
    <div style={{fontSize: size, lineHeight: 1.3, color, marginTop: 22, opacity: p, maxWidth: 900}}>{children}</div>
  );
};

/** Big number with a label, popping in at `at`. */
export const Stat: React.FC<{value: string; label: string; at: number; color?: string; dark?: boolean}> = ({
  value,
  label,
  at,
  color = C.blue,
  dark,
}) => {
  const p = useIn(at, 16);
  return (
    <div
      style={{
        background: dark ? "rgba(255,255,255,.08)" : "#fff",
        borderRadius: 28,
        padding: "22px 30px",
        opacity: p,
        scale: interpolate(p, [0, 1], [0.92, 1]),
        boxShadow: dark ? "none" : "0 10px 30px rgba(18,22,58,.08)",
        minWidth: 0,
      }}
    >
      <div style={{fontFamily: grotesk, fontWeight: 700, fontSize: 64, color, lineHeight: 1}}>{value}</div>
      <div style={{fontSize: 26, color: dark ? "#c8cdf5" : C.soft, marginTop: 8}}>{label}</div>
    </div>
  );
};

/** Text column to the right of the phone. */
export const Side: React.FC<{children: React.ReactNode; left?: number}> = ({children, left = 820}) => (
  <div style={{position: "absolute", left, right: 110, top: 0, bottom: 0, display: "flex", flexDirection: "column", justifyContent: "center"}}>
    {children}
  </div>
);

/** A shot the user films. Plays their file when `src` is set, otherwise shows what to film. */
export const UserShot: React.FC<{src: string; title: string; brief: string; file: string; caption: string}> = ({
  src,
  title,
  brief,
  file,
  caption,
}) => {
  const p = useIn(10);
  if (src)
    return (
      <AbsoluteFill style={{background: "#000"}}>
        <Video src={staticFile(src)} objectFit="cover" style={{width: 1920, height: 1080}} />
        <div
          style={{
            position: "absolute",
            left: 90,
            bottom: 80,
            background: "rgba(12,15,42,.78)",
            color: "#fff",
            fontFamily: grotesk,
            fontWeight: 600,
            fontSize: 44,
            padding: "18px 28px",
            borderRadius: 20,
            opacity: p,
          }}
        >
          {caption}
        </div>
      </AbsoluteFill>
    );
  return (
    <AbsoluteFill style={{padding: 90}}>
      <div
        style={{
          flex: 1,
          border: "4px dashed #8f9be8",
          borderRadius: 40,
          display: "flex",
          flexDirection: "column",
          justifyContent: "center",
          padding: "0 90px",
          background: "rgba(255,255,255,.04)",
        }}
      >
        <div style={{fontFamily: grotesk, fontWeight: 600, fontSize: 30, color: "#9fb0ff"}}>Your shot goes here</div>
        <div style={{fontFamily: grotesk, fontWeight: 700, fontSize: 72, color: "#fff", marginTop: 14, lineHeight: 1.05}}>{title}</div>
        <div style={{fontSize: 36, color: "#c8cdf5", marginTop: 26, lineHeight: 1.35, maxWidth: 1400}}>{brief}</div>
        <div style={{fontSize: 26, color: "#8f9be8", marginTop: 30}}>Save as video/public/user/{file}</div>
      </div>
    </AbsoluteFill>
  );
};
