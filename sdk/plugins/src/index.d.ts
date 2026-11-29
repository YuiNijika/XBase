interface XBasePlayerSnapshot {
  valid: boolean;
  health: number;
  armour: number;
  money: number;
  wantedLevel: number;
  x: number;
  y: number;
  z: number;
}

interface XBaseVehicleSnapshot {
  id: number;
  modelId: number;
  health: number;
  lights: boolean;
  locked: boolean;
  visible: boolean;
}

interface XBaseWorldSnapshot {
  hour: number;
  minute: number;
  weather: number;
  gravity: number;
}

interface XBaseGameSnapshot {
  worldReady: boolean;
  menuVisible: boolean;
  frameDelta: number;
  player?: XBasePlayerSnapshot;
  vehicle?: XBaseVehicleSnapshot;
  world?: XBaseWorldSnapshot;
}

interface XBaseRuntimeStats {
  memoryBytes: number;
  lastCallbackMs: number;
  overBudgetCount: number;
  state: "loading" | "loaded" | "reloading" | "error" | "disabled";
}

interface XBasePanelOption {
  value: string;
  label: string;
}

interface XBasePanelControl {
  kind:
    | "toggle"
    | "float"
    | "int"
    | "action"
    | "select"
    | "text"
    | "textarea"
    | "color"
    | "progress"
    | "radio"
    | "multiselect"
    | "heading"
    | "separator";
  id: string;
  label?: string;
  hint?: string;
  bounded?: boolean;
  min?: number;
  max?: number;
  step?: number;
  format?: string;
  text?: string;
  placeholder?: string;
  readOnly?: boolean;
  visibleWhen?: string;
  games?: Array<"sa" | "vc" | "iii">;
  options?: XBasePanelOption[];
}

interface XBasePanelSection {
  id: string;
  label?: string;
  hint?: string;
  columns?: number;
  inlineLayout?: boolean;
  controls: XBasePanelControl[];
}

interface XBasePanelPage {
  id: string;
  label: string;
  sections: XBasePanelSection[];
}

interface XBasePanelSpec {
  modId?: string;
  title?: string;
  subtitle?: string;
  version?: string;
  pages: XBasePanelPage[];
}

type GameCommand =
  | "player.heal"
  | "player.giveArmour"
  | "player.setHealth"
  | "player.setArmour"
  | "player.setMoney"
  | "player.setWantedLevel"
  | "player.clearWanted"
  | "vehicle.repair"
  | "vehicle.setEngine"
  | "vehicle.setLights"
  | "vehicle.setLocked"
  | "vehicle.unflip"
  | "vehicle.setAlwaysSkidMarks"
  | "vehicle.setDisableParticles"
  | "vehicle.setTrafficDensity"
  | "vehicle.getTrafficDensity"
  | "vehicle.getDisableParticles"
  | "vehicle.getAlwaysSkidMarks"
  | "world.setTime"
  | "world.setWeather"
  | "world.setNoWaterPhysics"
  | "world.getNoWaterPhysics"
  | "world.setGravity"
  | "teleport.to"
  | "scene.getMissionStatus"
  | "scene.startMission"
  | "scene.abortMission"
  | "scene.passMission"
  | "scene.setMissionTimerFrozen"
  | "scene.getMissionTimerFrozen"
  | "host.message";

interface XBasePluginApi {
  readonly version: string;
  readonly apiVersion: number;

  log: {
    info(message: unknown): void;
    warn(message: unknown): void;
    error(message: unknown): void;
  };

  storage: {
    get<T = unknown>(key: string): T | undefined;
    set(key: string, value: unknown): void;
  };

  timers: {
    setTimeout(callback: () => void, delayMs: number): number;
    setInterval(callback: () => void, delayMs: number): number;
    clearTimeout(id: number): void;
    clearInterval(id: number): void;
  };

  runtime: {
    stats(): XBaseRuntimeStats;
    memoryBytes(): number;
  };

  game: {
    snapshot(): XBaseGameSnapshot;
    read<T = unknown>(key?: string): T;
    invoke<T = Record<string, unknown>>(command: GameCommand, args?: Record<string, unknown>): T;
  };

  input: {
    isDown(key: number): boolean;
  };

  panel: {
    mount(spec: XBasePanelSpec | string): void;
    unmount(): void;
    bindValue(id: string, read?: () => number, write?: (value: number) => void): void;
    bindText(id: string, read?: () => string, write?: (value: string) => void): void;
    bindAction(id: string, action: () => void): void;
    notify(id: string, value: number): void;
    notifyText(id: string, value: string): void;
    show(): void;
    hide(): void;
  };

  overlay: {
    text(x: number, y: number, color: number, value: string): void;
    rectFilled(x1: number, y1: number, x2: number, y2: number, color: number): void;
    rect(
      x1: number,
      y1: number,
      x2: number,
      y2: number,
      color: number,
      thickness?: number,
    ): void;
    line(
      x1: number,
      y1: number,
      x2: number,
      y2: number,
      color: number,
      thickness?: number,
    ): void;
    displaySize(): { width: number; height: number };
  };

  host: {
    message(value: string): void;
  };
}

interface XBasePluginLifecycle {
  onLoad?(): void;
  onEnable?(): void;
  onDisable?(): void;
  onFrame?(deltaSeconds: number): void;
  onRender?(): void;
}

declare const xbase: XBasePluginApi;
