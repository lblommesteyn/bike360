import React from "react";
import {AbsoluteFill, Img, interpolate, staticFile, useCurrentFrame, useVideoConfig} from "remotion";
import {Video} from "@remotion/media";
import {C, Headline, Kicker, Line, Phone, Scene, Side, Stat, grotesk, inter, useIn} from "./parts";

const clamp = {extrapolateLeft: "clamp", extrapolateRight: "clamp"} as const;

export const Hook: React.FC = () => {
  const {fps} = useVideoConfig();
  const f = useCurrentFrame();
  return (
    <Scene dark>
      <AbsoluteFill style={{scale: interpolate(f, [0, 10 * fps], [1.04, 1.12])}}>
        <Video src={staticFile("footage/hook.mp4")} trimBefore={11 * fps} muted objectFit="cover" style={{width: 1920, height: 1080}} />
      </AbsoluteFill>
      <AbsoluteFill style={{background: "linear-gradient(90deg, rgba(12,15,42,.88) 0%, rgba(12,15,42,.55) 45%, rgba(12,15,42,0) 75%)"}} />
      <div style={{position: "absolute", left: 110, top: 0, bottom: 0, width: 980, display: "flex", flexDirection: "column", justifyContent: "center"}}>
        <Kicker color="#9fb0ff" at={4}>I ride Toronto's bike share, next to delivery riders all day.</Kicker>
        <Line at={4 * 30} size={40} color="#fff">How cheaply can a bike warn you about the car behind you?</Line>
        <div style={{height: 50}} />
        <Headline size={130} at={10.6 * 30} color="#fff">43%</Headline>
        <Line at={11 * 30} size={46} color="#fff">of Ontario cyclist deaths involving a car were hit from behind.</Line>
        <Line at={11.6 * 30} size={26} color="#aab3e8">Western University study, 131 cyclist deaths, 2010 to 2015</Line>
      </div>
    </Scene>
  );
};

export const Title: React.FC = () => {
  const f = useCurrentFrame();
  return (
    <Scene>
      <AbsoluteFill style={{alignItems: "center", justifyContent: "center", textAlign: "center"}}>
        <div style={{display: "flex", alignItems: "center", gap: 26, opacity: useIn(2, 20)}}>
          <svg width="120" height="120" viewBox="0 0 120 120">
            <circle cx="60" cy="60" r="56" fill={C.blue} />
            {[0, 1, 2].map((i) => (
              <path
                key={i}
                d={`M60 60 L${60 - 40 - i * 4} ${60 + 22 + i * 6} A${46 + i * 4} ${46 + i * 4} 0 0 0 ${60 + 40 + i * 4} ${60 + 22 + i * 6} Z`}
                fill="#fff"
                opacity={interpolate((f + i * 10) % 45, [0, 45], [0.45, 0])}
              />
            ))}
            <circle cx="60" cy="60" r="10" fill="#fff" />
          </svg>
          <div style={{fontFamily: grotesk, fontWeight: 700, fontSize: 150, letterSpacing: -4}}>Bike360</div>
        </div>
        <Line at={16} size={52} color={C.ink}>The rear alarm that can't crash.</Line>
        <Line at={26} size={34} color={C.blue}>Built on QNX 8.0</Line>
      </AbsoluteFill>
    </Scene>
  );
};

export const Radar: React.FC = () => {
  const {fps} = useVideoConfig();
  return (
    <Scene>
      <Phone src="footage/radar_chase.mp4" trimBefore={7.5 * fps} />
      <Side>
        <Kicker>Live from QNX</Kicker>
        <Headline>Amber under 3 m.</Headline>
        <Headline at={14} color={C.red}>Red under 1.5 m.</Headline>
        <div style={{display: "flex", gap: 24, marginTop: 48}}>
          <Stat at={8.6 * fps} value="0.16 ms" label="sensor frame to alarm decision" />
        </div>
      </Side>
    </Scene>
  );
};

export const Passes: React.FC = () => (
  <Scene>
    <Phone src="footage/passes.mp4" trimBefore={15} />
    <Side>
      <Kicker>Every close pass</Kicker>
      <Headline>Logged with distance and closing speed.</Headline>
      <Line>One tap shares a ride report that cites Ontario's 1 m passing law.</Line>
    </Side>
  </Scene>
);

/** Two worlds on one QNX system: CPU 3 for the safety core, CPUs 0 to 2 for everything else. */
export const Arch: React.FC = () => {
  const {fps} = useVideoConfig();
  const a = useIn(6, 20);
  const b = useIn(2.2 * fps, 20);
  const c = useIn(5 * fps, 20);
  const box = (x: number, y: number, w: number, h: number, fill: string, text: string, sub: string, color = "#fff", op = 1) => (
    <g opacity={op}>
      <rect x={x} y={y} width={w} height={h} rx={22} fill={fill} />
      <text x={x + w / 2} y={y + h / 2 - 4} textAnchor="middle" fontFamily={grotesk} fontWeight={700} fontSize={34} fill={color}>
        {text}
      </text>
      <text x={x + w / 2} y={y + h / 2 + 32} textAnchor="middle" fontFamily={inter} fontSize={22} fill={color} opacity={0.8}>
        {sub}
      </text>
    </g>
  );
  return (
    <Scene>
      <div style={{position: "absolute", left: 110, top: 80}}>
        <Kicker>The design</Kicker>
        <Headline size={68}>Two worlds on one QNX system.</Headline>
      </div>
      <svg viewBox="0 0 1700 640" style={{position: "absolute", left: 110, top: 330, width: 1700, height: 640}}>
        {/* CPU lanes */}
        {[0, 1, 2, 3].map((i) => (
          <g key={i}>
            <rect x={i * 300 + (i === 3 ? 60 : 0)} y={0} width={270} height={560} rx={30} fill={i === 3 ? "#dfe5ff" : "#ffffff"} opacity={a} />
            <text x={i * 300 + (i === 3 ? 60 : 0) + 135} y={605} textAnchor="middle" fontFamily={inter} fontWeight={600} fontSize={26} fill={C.soft} opacity={a}>
              CPU {i}
            </text>
          </g>
        ))}
        {/* allowed to fail */}
        {box(20, 40, 830, 120, "#8b5cf6", "Dashboard", "phone UI, capped at 15% CPU (SCHED_SPORADIC)", "#fff", b)}
        {box(20, 190, 830, 110, "#5b6491", "Supervisor", "restarts anything that crashes or freezes", "#fff", b)}
        {box(20, 330, 830, 110, "#ff9500", "Anything else", "even 8 runaway processes", "#fff", b)}
        <text x={435} y={505} textAnchor="middle" fontFamily={grotesk} fontWeight={600} fontSize={30} fill={C.soft} opacity={b}>
          allowed to fail
        </text>
        {/* wall */}
        <line x1={885} y1={-10} x2={885} y2={570} stroke={C.red} strokeWidth={6} strokeDasharray="14 12" opacity={b} />
        {/* safety */}
        {box(940, 40, 230, 480, C.blue, "Safety", "", "#fff", c)}
        <text x={1055} y={330} textAnchor="middle" fontFamily={grotesk} fontWeight={700} fontSize={34} fill="#fff" opacity={c}>core</text>
        <text x={1055} y={380} textAnchor="middle" fontFamily={inter} fontSize={22} fill="#fff" opacity={c * 0.85}>SCHED_FIFO 40</text>
        <text x={1055} y={410} textAnchor="middle" fontFamily={inter} fontSize={22} fill="#fff" opacity={c * 0.85}>alone on CPU 3</text>
        {/* sensor and buzzer */}
        <g opacity={c}>
          <rect x={1330} y={90} width={330} height={120} rx={22} fill={C.ink} />
          <text x={1495} y={160} textAnchor="middle" fontFamily={grotesk} fontWeight={700} fontSize={32} fill="#fff">Rear sensor</text>
          <rect x={1330} y={330} width={330} height={120} rx={22} fill={C.ink} />
          <text x={1495} y={400} textAnchor="middle" fontFamily={grotesk} fontWeight={700} fontSize={32} fill="#fff">Buzzer</text>
          <path d="M1330 150 H1185" stroke={C.ink} strokeWidth={6} />
          <polygon points="1170,150 1192,138 1192,162" fill={C.ink} />
          <path d="M1185 390 H1318" stroke={C.ink} strokeWidth={6} />
          <polygon points="1332,390 1310,378 1310,402" fill={C.ink} />
          <text x={1258} y={135} textAnchor="middle" fontFamily={inter} fontSize={22} fill={C.soft}>16 Hz</text>
          <text x={1258} y={375} textAnchor="middle" fontFamily={inter} fontSize={22} fill={C.soft}>alarm</text>
        </g>
      </svg>
    </Scene>
  );
};

/** Captions placed at moments measured from the take's state log. */
const Beat: React.FC<{at: number; until: number; children: React.ReactNode; color?: string}> = ({at, until, children, color = C.ink}) => {
  const f = useCurrentFrame();
  const o = interpolate(f, [at, at + 8, until - 8, until], [0, 1, 1, 0], clamp);
  return (
    <div style={{position: "absolute", left: 0, right: 0, top: 0, opacity: o, translate: `0px ${interpolate(o, [0, 1], [16, 0])}px`}}>
      <div style={{fontFamily: grotesk, fontWeight: 700, fontSize: 70, lineHeight: 1.05, color, letterSpacing: -1, whiteSpace: "pre-line"}}>{children}</div>
    </div>
  );
};

export const Crash: React.FC<{trim: number; crashAt: number; backAt: number; hangAt: number; replacedAt: number}> = ({
  trim,
  crashAt,
  backAt,
  hangAt,
  replacedAt,
}) => {
  const {fps, durationInFrames} = useVideoConfig();
  const t = (s: number) => Math.round((s - trim) * fps);
  return (
    <Scene>
      <Phone src="footage/crash.mp4" trimBefore={trim * fps} />
      <Side>
        <Kicker>Break it on purpose</Kicker>
        <div style={{position: "relative", height: 300}}>
          <Beat at={0} until={t(crashAt)}>Crash the dashboard.</Beat>
          <Beat at={t(crashAt)} until={t(hangAt)} color={C.blue}>
            Back in {(backAt - crashAt).toFixed(1)} s.{"\n"}Safety core never noticed.
          </Beat>
          <Beat at={t(hangAt)} until={t(replacedAt)}>Freeze it.</Beat>
          <Beat at={t(replacedAt)} until={durationInFrames} color={C.blue}>
            Killed and replaced by the supervisor.
          </Beat>
        </div>
        <Line at={10}>Safety core restarts: 0</Line>
      </Side>
    </Scene>
  );
};

export const Storm: React.FC<{trim: number; alertAt: number}> = ({trim, alertAt}) => {
  const {fps} = useVideoConfig();
  return (
    <Scene>
      <Phone src="footage/storm.mp4" trimBefore={trim * fps} />
      <Side>
        <Kicker color={C.amber}>CPU storm</Kicker>
        <Headline>8 runaway processes on every CPU.</Headline>
        <div style={{display: "flex", gap: 24, marginTop: 44}}>
          <Stat at={Math.round((alertAt - trim) * fps)} value="0.75 m" label="close pass caught mid-storm" color={C.red} />
          <Stat at={Math.round((alertAt - trim) * fps) + 20} value="2.4 ms" label="worst safety-loop delay" />
        </div>
      </Side>
    </Scene>
  );
};

export const AB: React.FC = () => {
  const {fps} = useVideoConfig();
  const rows = [
    {name: "Core isolation + real-time priority", missed: 0, worst: "2.1 ms", color: C.blue},
    {name: "Real-time priority only", missed: 0, worst: "1.9 ms", color: "#6a7dff"},
    {name: "Neither", missed: 534, worst: "143 ms", color: C.red},
  ];
  return (
    <Scene>
      <div style={{position: "absolute", left: 110, right: 110, top: 90}}>
        <Kicker>Same storm, protections on and off</Kicker>
        <Headline size={68}>Deadlines missed in 20 seconds</Headline>
        <div style={{marginTop: 70, display: "grid", gap: 46}}>
          {rows.map((r, i) => (
            <ABRow key={r.name} r={r} i={i} />
          ))}
        </div>
        <Line at={4.5 * fps} size={28}>Measured on QNX 8.0: one tick every 10 ms, a miss is a tick more than 10 ms late.</Line>
      </div>
    </Scene>
  );
};

const ABRow: React.FC<{r: {name: string; missed: number; worst: string; color: string}; i: number}> = ({r, i}) => {
  const {fps} = useVideoConfig();
  const p = useIn(1.2 * fps + i * 0.9 * fps, 30);
  return (
              <div style={{opacity: useIn(0.6 * fps + i * 0.9 * fps, 14)}}>
                <div style={{display: "flex", justifyContent: "space-between", fontSize: 32, marginBottom: 12}}>
                  <span style={{fontWeight: 600}}>{r.name}</span>
                  <span style={{color: C.soft}}>worst delay {r.worst}</span>
                </div>
                <div style={{display: "flex", alignItems: "center", gap: 24}}>
                  <div style={{flex: 1, height: 58, background: "#fff", borderRadius: 16, overflow: "hidden"}}>
                    <div style={{width: `${(r.missed / 534) * 100 * p}%`, height: "100%", background: r.color, borderRadius: 16}} />
                  </div>
                  <div style={{fontFamily: grotesk, fontWeight: 700, fontSize: 64, width: 170, textAlign: "right", color: r.missed ? C.red : C.blue}}>
                    {Math.round(r.missed * p)}
                  </div>
                </div>
              </div>
  );
};

export const Trace: React.FC<{trim: number}> = ({trim}) => {
  const {fps} = useVideoConfig();
  return (
    <Scene>
      <Phone src="footage/trace.mp4" trimBefore={trim * fps} />
      <Side>
        <Kicker>Proof from the QNX kernel</Kicker>
        <Headline>A real kernel trace, recorded during the storm.</Headline>
        <div style={{display: "grid", gridTemplateColumns: "1fr 1fr", gap: 24, marginTop: 44}}>
          <Stat at={2 * fps} value="0.0%" label="of the storm ran on CPU 3" />
          <Stat at={2.6 * fps} value="11 µs" label="safety core wake-up, p99" />
        </div>
      </Side>
    </Scene>
  );
};

export const Kill: React.FC = () => {
  const {fps} = useVideoConfig();
  const f = useCurrentFrame();
  const n = Math.min(100, Math.floor(interpolate(f, [0.8 * fps, 4.2 * fps], [0, 100], clamp)));
  return (
    <Scene dark>
      <div style={{position: "absolute", left: 110, right: 110, top: 110}}>
        <Kicker color="#9fb0ff">kill -9, 100 times</Kicker>
        <Headline size={72} color="#fff">We killed the safety core itself.</Headline>
        <div style={{display: "grid", gridTemplateColumns: "repeat(50, 1fr)", gap: 8, marginTop: 60, maxWidth: 1500}}>
          {Array.from({length: 100}, (_, i) => (
            <div key={i} style={{height: 26, borderRadius: 6, background: i < n ? "#5c78ff" : "rgba(255,255,255,.1)"}} />
          ))}
        </div>
        <div style={{display: "flex", gap: 28, marginTop: 56}}>
          <Stat dark at={4.4 * fps} value="100 / 100" label="re-armed" color="#fff" />
          <Stat dark at={5 * fps} value="14 ms" label="typical restart" color="#9fb0ff" />
          <Stat dark at={5.6 * fps} value="24 ms" label="worst" color="#9fb0ff" />
        </div>
      </div>
    </Scene>
  );
};

const BOOT = [
  ["", "---> Bike360 safety core (boot image)", 1],
  ["0.904", "safety  pinned to CPU mask 0x8", 1],
  ["0.906", "safety  running SCHED_FIFO priority 40", 1],
  ["0.911", "safety  safety core up, alert < 1.50 m", 2],
  ["1.011", "dev     /dev/bike360 up", 1],
  ["1.012", "dash    SCHED_SPORADIC: priority 12 for 15 ms every 100 ms", 0],
  ["", "---> Mounting file systems", 0],
  ["", "---> Starting Networking", 0],
  ["1.774", "dash    dashboard up on http port 8080", 0],
  ["", "[/dev/bike360] state=CAUTION range_m=2.96 closing_mps=1.85", 1],
  ["", "[/dev/bike360] state=ALERT range_m=1.32 closing_mps=2.91", 2],
  ["", "safety  close pass #2: min 0.73 m, closing 3.2 m/s", 1],
] as const;

export const Boot: React.FC = () => {
  const {fps} = useVideoConfig();
  const f = useCurrentFrame();
  return (
    <Scene dark>
      <div style={{position: "absolute", left: 110, top: 90}}>
        <Kicker color="#9fb0ff">Starts first</Kicker>
        <Headline size={66} color="#fff">Armed 0.91 s after the kernel starts.</Headline>
      </div>
      <div
        style={{
          position: "absolute",
          left: 110,
          right: 110,
          top: 330,
          bottom: 90,
          background: "#070918",
          borderRadius: 26,
          padding: "34px 40px",
          fontFamily: "Menlo, ui-monospace, monospace",
          fontSize: 27,
          lineHeight: 1.62,
          overflow: "hidden",
        }}
      >
        {BOOT.map(([t, text, hl], i) => {
          const at = 0.6 * fps + i * 0.55 * fps;
          const o = interpolate(f, [at, at + 5], [0, 1], clamp);
          return (
            <div key={i} style={{opacity: o, color: hl === 2 ? "#ff8fa3" : hl === 1 ? "#a8b6ff" : "#8b90b8", whiteSpace: "pre"}}>
              <span style={{color: "#5d6390"}}>{t ? `[${t.padStart(9, " ")}] ` : "            "}</span>
              {text}
            </div>
          );
        })}
      </div>
      <div style={{position: "absolute", right: 140, bottom: 110, fontSize: 22, color: "#5d6390"}}>QNX serial console, this boot (abridged)</div>
    </Scene>
  );
};

export const Outro: React.FC = () => (
  <Scene>
    <AbsoluteFill style={{alignItems: "center", justifyContent: "center", textAlign: "center"}}>
      <Headline size={130} at={4}>Bike360</Headline>
      <Line at={14} size={48} color={C.ink}>The alarm that keeps working when everything else fails.</Line>
      <Line at={26} size={36} color={C.blue}>github.com/lblommesteyn/bike360</Line>
      <Line at={34} size={28}>QNX Global Hackathon 2026 · Automotive & Mobility</Line>
    </AbsoluteFill>
  </Scene>
);

/** The real helmet unit, with numbered callouts. Photo is 1122x1402. */
export const Build: React.FC = () => {
  const {fps} = useVideoConfig();
  const f = useCurrentFrame();
  const h = 960, k = h / 1402, w = 1122 * k;
  const pts = [
    {x: 310, y: 975, n: "Distance sensor, facing back"},
    {x: 565, y: 335, n: "Arduino Uno, 16 readings a second"},
    {x: 400, y: 385, n: "Buzzer"},
    {x: 690, y: 215, n: "Raspberry Pi: QNX on the helmet, next"},
    {x: 745, y: 455, n: "Battery"},
  ];
  const p = useIn(4, 22);
  return (
    <Scene>
      <div style={{position: "absolute", left: 200, top: 60, width: w, height: h, borderRadius: 40, overflow: "hidden", opacity: p,
        boxShadow: "0 40px 80px rgba(18,22,58,.25)", translate: `0px ${interpolate(p, [0, 1], [40, 0])}px`}}>
        <Img src={staticFile("user/helmet.png")} style={{width: w, height: h, scale: interpolate(f, [0, 8 * fps], [1, 1.05])}} />
        {pts.map((q, i) => (
          <Dot key={i} x={q.x * k} y={q.y * k} n={i + 1} at={0.9 * fps + i * 0.7 * fps} />
        ))}
      </div>
      <Side left={1050}>
        <Kicker>The build</Kicker>
        <Headline size={66}>About $30 of parts.</Headline>
        <div style={{marginTop: 36, display: "grid", gap: 16}}>
          {pts.map((q, i) => (
            <Item key={i} n={i + 1} text={q.n} at={0.9 * fps + i * 0.7 * fps} />
          ))}
        </div>
        <Line at={4.6 * fps} size={24}>Plus the computer running QNX. The Pi got soaked in the Toronto rain, so this demo runs QNX 8.0 in a VM. The same build already cross-compiles for the Pi's ARM64 chip.</Line>
      </Side>
    </Scene>
  );
};

const Dot: React.FC<{x: number; y: number; n: number; at: number}> = ({x, y, n, at}) => {
  const o = useIn(at, 12);
  return (
    <div style={{position: "absolute", left: x - 26, top: y - 26, width: 52, height: 52, borderRadius: 26, background: C.blue, color: "#fff",
      border: "4px solid #fff", display: "grid", placeItems: "center", fontFamily: grotesk, fontWeight: 700, fontSize: 26, opacity: o,
      scale: interpolate(o, [0, 1], [0.6, 1])}}>{n}</div>
  );
};

const Item: React.FC<{n: number; text: string; at: number}> = ({n, text, at}) => (
  <div style={{display: "flex", gap: 18, alignItems: "center", fontSize: 30, opacity: useIn(at, 12)}}>
    <span style={{width: 44, height: 44, borderRadius: 22, background: C.blue, color: "#fff", display: "grid", placeItems: "center",
      fontFamily: grotesk, fontWeight: 700, fontSize: 22, flex: "none"}}>{n}</span>
    {text}
  </div>
);

/** The user's own clip: real sensor and buzzer, with its real audio. 1080x1200. */
export const HandClip: React.FC = () => {
  const h = 900, w = (h * 1080) / 1200;
  const p = useIn(2, 16);
  return (
    <Scene>
      <div style={{position: "absolute", left: 200, top: 90, width: w, height: h, borderRadius: 40, overflow: "hidden", opacity: p,
        boxShadow: "0 40px 80px rgba(18,22,58,.25)"}}>
        <Video src={staticFile("user/hardware.mp4")} objectFit="cover" muted playbackRate={0.93} style={{width: w, height: h}} />
      </div>
      <Side left={1110}>
        <Kicker>Real hardware, sound on</Kicker>
        <Headline size={70}>Real sensor. Real buzzer. QNX decides.</Headline>
        <Line at={20} size={30}>Every reading goes to the safety core on QNX, and the alarm comes back to the board.</Line>
      </Side>
    </Scene>
  );
};
