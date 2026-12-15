import React from "react";
import {Composition} from "remotion";
import {Demo} from "./Demo";

export const RemotionRoot: React.FC = () => (
  <Composition
    id="Bike360Demo"
    component={Demo}
    durationInFrames={Math.round(166.9 * 30)}
    fps={30}
    width={1920}
    height={1080}
    defaultProps={{scratchVoice: false, shotHardware: "", shotCrash: ""}}
  />
);
