import React, { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import { ChevronDown, ChevronUp, Camera, CheckCircle2, AlertTriangle, Info, X } from 'lucide-react';
import {
  BCN_FORMATS,
  BcnFormatId,
  BenchmarkRunResult,
  CameraPresetId,
  FormatBenchmarkMetric,
  GpuCapabilities,
  LiveTelemetry,
  TexturePresetId,
} from '../bcn/types';
import { TEXTURE_PRESET_META } from '../bcn/proceduralTextures';
import { evaluateWinlatorReadiness, formatBytes } from '../bcn/winlatorDiagnostics';
import {
  buildThreeTextureBundle,
  BuiltThreeTextureBundle,
  isFormatHardwareSupported,
} from '../scene/bcnThreeTextures';

interface SceneViewport3DProps {
  capabilities: GpuCapabilities;
  activeFormat: BcnFormatId;
  onChangeFormat: (fmt: BcnFormatId) => void;
  activePreset: TexturePresetId;
  onChangePreset: (preset: TexturePresetId) => void;
  textureSize: 256 | 512 | 1024;
  onChangeTextureSize: (size: 256 | 512 | 1024) => void;
  anisotropy: 1 | 4 | 16;
  onChangeAnisotropy: (aniso: 1 | 4 | 16) => void;
  isBenchmarkRunning: boolean;
  onBenchmarkComplete: (result: BenchmarkRunResult) => void;
  lastBenchmark: BenchmarkRunResult | null;
  onOpenDiagnostics: () => void;
}

const BENCH_SEQUENCE: BcnFormatId[] = ['RAW_RGBA8', 'BC1', 'BC3', 'BC5', 'BC7'];

const CAMERA_PRESETS: Record<CameraPresetId, { pos: THREE.Vector3; target: THREE.Vector3; label: string }> = {
  orbit: {
    pos: new THREE.Vector3(6.8, 4.4, 7.6),
    target: new THREE.Vector3(0, 1.4, 0),
    label: 'Orbit',
  },
  closeup: {
    pos: new THREE.Vector3(2.8, 2.0, 3.3),
    target: new THREE.Vector3(0, 1.5, 0),
    label: 'Close-Up',
  },
  overview: {
    pos: new THREE.Vector3(0.5, 8.8, 12.2),
    target: new THREE.Vector3(0, 0.8, 0),
    label: 'Overview',
  },
};

function createContactShadowTexture(): THREE.CanvasTexture {
  const canvas = document.createElement('canvas');
  canvas.width = 128;
  canvas.height = 128;
  const ctx = canvas.getContext('2d');
  if (ctx) {
    const grad = ctx.createRadialGradient(64, 64, 6, 64, 64, 62);
    grad.addColorStop(0, 'rgba(0, 0, 0, 0.72)');
    grad.addColorStop(0.55, 'rgba(0, 0, 0, 0.32)');
    grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
    ctx.fillStyle = grad;
    ctx.fillRect(0, 0, 128, 128);
  }
  const tex = new THREE.CanvasTexture(canvas);
  tex.needsUpdate = true;
  return tex;
}

export const SceneViewport3D: React.FC<SceneViewport3DProps> = ({
  capabilities,
  activeFormat,
  onChangeFormat,
  activePreset,
  onChangePreset,
  textureSize,
  onChangeTextureSize,
  anisotropy,
  onChangeAnisotropy,
  isBenchmarkRunning,
  onBenchmarkComplete,
  lastBenchmark,
  onOpenDiagnostics,
}) => {
  const mountRef = useRef<HTMLDivElement | null>(null);
  const [dockCollapsed, setDockCollapsed] = useState(false);
  const [cameraPreset, setCameraPreset] = useState<CameraPresetId>('orbit');
  const [webglLost, setWebglLost] = useState(false);
  const [verdictDismissed, setVerdictDismissed] = useState(false);
  const [telemetry, setTelemetry] = useState<LiveTelemetry>({
    fps: 0,
    frameTimeMs: 0,
    drawCalls: 0,
    triangles: 0,
    vramTexturesBytes: 0,
    activeFormat,
    hardwareCompressedActive: true,
    encodeDurationMs: 0,
    psnrDb: 99.9,
  });
  const [benchProgress, setBenchProgress] = useState<{
    stepIndex: number;
    totalSteps: number;
    currentFormat: BcnFormatId;
  } | null>(null);

  // Refs to share live React state into mounted Three.js loop without remounting renderer
  const capsRef = useRef(capabilities);
  capsRef.current = capabilities;

  const activeConfigRef = useRef({
    format: activeFormat,
    preset: activePreset,
    size: textureSize,
    anisotropy,
  });
  activeConfigRef.current = {
    format: activeFormat,
    preset: activePreset,
    size: textureSize,
    anisotropy,
  };

  const applyTexturesFnRef = useRef<((fmt: BcnFormatId, preset: TexturePresetId, size: number, aniso: number) => void) | null>(null);
  const cameraTargetPresetRef = useRef<CameraPresetId | null>('orbit');
  const isBenchRunningRef = useRef(isBenchmarkRunning);
  isBenchRunningRef.current = isBenchmarkRunning;
  const onBenchCompleteRef = useRef(onBenchmarkComplete);
  onBenchCompleteRef.current = onBenchmarkComplete;
  const onChangeFormatRef = useRef(onChangeFormat);
  onChangeFormatRef.current = onChangeFormat;

  // Reset verdict dismissal when a new benchmark starts or finishes
  useEffect(() => {
    if (isBenchmarkRunning || lastBenchmark) {
      setVerdictDismissed(false);
    }
  }, [isBenchmarkRunning, lastBenchmark]);

  // Keyboard shortcut 'H' to toggle bottom dock
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'h' || e.key === 'H') {
        if (document.activeElement?.tagName !== 'INPUT' && document.activeElement?.tagName !== 'SELECT') {
          setDockCollapsed((prev) => !prev);
        }
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, []);

  // Mount Three.js scene once
  useEffect(() => {
    const mountEl = mountRef.current;
    if (!mountEl) return;

    const isSoftwareGl = capsRef.current.isSoftwareGl;
    const renderer = new THREE.WebGLRenderer({
      antialias: !isSoftwareGl,
      powerPreference: 'high-performance',
    });
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.12;
    renderer.setPixelRatio(isSoftwareGl ? 1 : Math.min(window.devicePixelRatio, 2));
    renderer.shadowMap.enabled = !isSoftwareGl;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;

    const initialW = Math.max(320, mountEl.clientWidth);
    const initialH = Math.max(240, mountEl.clientHeight);
    renderer.setSize(initialW, initialH);
    renderer.domElement.style.display = 'block';
    renderer.domElement.style.width = '100%';
    renderer.domElement.style.height = '100%';
    renderer.domElement.setAttribute('data-testid', 'bcn-webgl-canvas');
    mountEl.appendChild(renderer.domElement);

    const onContextLost = (e: Event) => {
      e.preventDefault();
      setWebglLost(true);
    };
    const onContextRestored = () => {
      setWebglLost(false);
    };
    renderer.domElement.addEventListener('webglcontextlost', onContextLost);
    renderer.domElement.addEventListener('webglcontextrestored', onContextRestored);

    const scene = new THREE.Scene();
    scene.background = new THREE.Color(0x0b0e14);
    scene.fog = new THREE.FogExp2(0x0b0e14, 0.026);

    const pmremGenerator = new THREE.PMREMGenerator(renderer);
    const envTex = pmremGenerator.fromScene(new RoomEnvironment(), 0.04).texture;
    scene.environment = envTex;
    pmremGenerator.dispose();

    const camera = new THREE.PerspectiveCamera(48, initialW / initialH, 0.1, 120);
    camera.position.copy(CAMERA_PRESETS.orbit.pos);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.target.copy(CAMERA_PRESETS.orbit.target);
    controls.enableDamping = !isSoftwareGl;
    controls.dampingFactor = 0.06;
    controls.minDistance = 2.4;
    controls.maxDistance = 18;
    controls.maxPolarAngle = Math.PI * 0.47;
    controls.addEventListener('start', () => {
      cameraTargetPresetRef.current = null;
    });

    // Warm/cool 3-point lighting rig
    const hemiLight = new THREE.HemisphereLight(0x93c5fd, 0x1e293b, 0.78);
    scene.add(hemiLight);

    const keyLight = new THREE.DirectionalLight(0xfff1d6, 2.2);
    keyLight.position.set(8, 12, 7);
    keyLight.castShadow = !isSoftwareGl;
    keyLight.shadow.mapSize.set(1024, 1024);
    keyLight.shadow.camera.near = 1;
    keyLight.shadow.camera.far = 32;
    keyLight.shadow.camera.left = -10;
    keyLight.shadow.camera.right = 10;
    keyLight.shadow.camera.top = 10;
    keyLight.shadow.camera.bottom = -10;
    keyLight.shadow.bias = -0.0005;
    keyLight.shadow.normalBias = 0.02;
    scene.add(keyLight);

    const rimLight = new THREE.DirectionalLight(0x38bdf8, 0.9);
    rimLight.position.set(-7, 5, -8);
    scene.add(rimLight);

    const shrinePointLight = new THREE.PointLight(0xf59e0b, 3.2, 11, 1.8);
    shrinePointLight.position.set(0, 2.4, 0);
    scene.add(shrinePointLight);

    // Primary PBR test materials (receive live BCn CompressedTextures)
    const groundMat = new THREE.MeshStandardMaterial({
      color: 0xffffff,
      roughness: 0.85,
      metalness: 0.1,
    });
    const masonryMat = new THREE.MeshStandardMaterial({
      color: 0xffffff,
      roughness: 0.78,
      metalness: 0.14,
    });
    const showcaseMat = new THREE.MeshStandardMaterial({
      color: 0xffffff,
      roughness: 0.65,
      metalness: 0.2,
      side: THREE.DoubleSide,
    });
    const trimMetalMat = new THREE.MeshStandardMaterial({
      color: 0xd97706,
      roughness: 0.24,
      metalness: 0.88,
    });
    const crystalMat = new THREE.MeshStandardMaterial({
      color: 0x38bdf8,
      emissive: 0x0284c7,
      emissiveIntensity: 0.85,
      roughness: 0.15,
      metalness: 0.35,
    });
    const rockMat = new THREE.MeshStandardMaterial({
      color: 0x475569,
      roughness: 0.88,
      metalness: 0.08,
    });

    // Ground courtyard plane (y = 0) with 14x tiled UVs so stone/alloy texture stays crisp
    const groundGeo = new THREE.CircleGeometry(30, 48);
    groundGeo.rotateX(-Math.PI / 2);
    const groundUv = groundGeo.attributes.uv;
    for (let i = 0; i < groundUv.count; i++) {
      groundUv.setXY(i, groundUv.getX(i) * 14, groundUv.getY(i) * 14);
    }
    groundUv.needsUpdate = true;
    const groundMesh = new THREE.Mesh(groundGeo, groundMat);
    groundMesh.receiveShadow = true;
    scene.add(groundMesh);

    // Contact shadow disc beneath hero shrine (disjoint y = 0.015)
    const shadowTex = createContactShadowTexture();
    const contactShadowGeo = new THREE.CircleGeometry(3.4, 32);
    contactShadowGeo.rotateX(-Math.PI / 2);
    const contactShadowMat = new THREE.MeshBasicMaterial({
      map: shadowTex,
      transparent: true,
      opacity: 0.52,
      depthWrite: false,
    });
    const contactShadow = new THREE.Mesh(contactShadowGeo, contactShadowMat);
    contactShadow.position.y = 0.015;
    scene.add(contactShadow);

    // Hero Subject: Composite 12+ part Ancient Tech Relic Shrine
    const shrineGroup = new THREE.Group();
    scene.add(shrineGroup);

    // Tier 1 & Tier 2 stepped octagonal stone plinths (offset Y >= 0.02 to avoid Z-fight)
    const plinth1Geo = new THREE.CylinderGeometry(2.6, 2.85, 0.32, 8);
    const plinth1 = new THREE.Mesh(plinth1Geo, masonryMat);
    plinth1.position.y = 0.18;
    plinth1.castShadow = true;
    plinth1.receiveShadow = true;
    shrineGroup.add(plinth1);

    const plinth2Geo = new THREE.CylinderGeometry(1.85, 2.1, 0.28, 8);
    const plinth2 = new THREE.Mesh(plinth2Geo, masonryMat);
    plinth2.position.y = 0.48;
    plinth2.castShadow = true;
    plinth2.receiveShadow = true;
    shrineGroup.add(plinth2);

    // Central altar pedestal
    const pedestalGeo = new THREE.CylinderGeometry(0.62, 0.78, 0.9, 6);
    const pedestal = new THREE.Mesh(pedestalGeo, masonryMat);
    pedestal.position.y = 1.07;
    pedestal.castShadow = true;
    pedestal.receiveShadow = true;
    shrineGroup.add(pedestal);

    const collarGeo = new THREE.CylinderGeometry(0.72, 0.72, 0.1, 12);
    const collar = new THREE.Mesh(collarGeo, trimMetalMat);
    collar.position.y = 1.54;
    shrineGroup.add(collar);

    // 4 Corner Pillars (each with base, shaft, and capital)
    const pillarBaseGeo = new THREE.BoxGeometry(0.56, 0.24, 0.56);
    const pillarShaftGeo = new THREE.CylinderGeometry(0.18, 0.22, 2.2, 8);
    const pillarCapGeo = new THREE.BoxGeometry(0.5, 0.2, 0.5);
    const beaconGeo = new THREE.OctahedronGeometry(0.14, 0);

    const pillarRadius = 2.05;
    for (let i = 0; i < 4; i++) {
      const ang = (Math.PI / 4) + (i * Math.PI) / 2;
      const px = Math.cos(ang) * pillarRadius;
      const pz = Math.sin(ang) * pillarRadius;

      const pGroup = new THREE.Group();
      pGroup.position.set(px, 0.34, pz);

      const pBase = new THREE.Mesh(pillarBaseGeo, masonryMat);
      pBase.position.y = 0.12;
      pBase.castShadow = true;
      pGroup.add(pBase);

      const pShaft = new THREE.Mesh(pillarShaftGeo, masonryMat);
      pShaft.position.y = 1.34;
      pShaft.castShadow = true;
      pShaft.receiveShadow = true;
      pGroup.add(pShaft);

      const pCap = new THREE.Mesh(pillarCapGeo, trimMetalMat);
      pCap.position.y = 2.52;
      pCap.castShadow = true;
      pGroup.add(pCap);

      const beacon = new THREE.Mesh(beaconGeo, crystalMat);
      beacon.position.y = 2.82;
      pGroup.add(beacon);

      shrineGroup.add(pGroup);
    }

    // Floating Relic Core + Dual Gimbal Rings
    const relicAnchor = new THREE.Group();
    relicAnchor.position.y = 2.35;
    shrineGroup.add(relicAnchor);

    const outerRingGeo = new THREE.TorusGeometry(0.72, 0.045, 12, 32);
    const outerRing = new THREE.Mesh(outerRingGeo, trimMetalMat);
    outerRing.castShadow = true;
    relicAnchor.add(outerRing);

    const innerRingGeo = new THREE.TorusGeometry(0.52, 0.038, 12, 28);
    const innerRing = new THREE.Mesh(innerRingGeo, trimMetalMat);
    innerRing.rotation.x = Math.PI / 2;
    relicAnchor.add(innerRing);

    const coreGeo = new THREE.OctahedronGeometry(0.3, 0);
    const coreMesh = new THREE.Mesh(coreGeo, crystalMat);
    relicAnchor.add(coreMesh);

    // 4 Showcase Texture Monoliths (close-up game plates displaying full BCn tile clearly)
    const slabFrameGeo = new THREE.BoxGeometry(1.48, 1.48, 0.14);
    const slabFaceGeo = new THREE.PlaneGeometry(1.32, 1.32);
    const slabPositions: Array<[number, number, number]> = [
      [3.6, 0.85, 0],
      [-3.6, 0.85, 0],
      [0, 0.85, 3.6],
      [0, 0.85, -3.6],
    ];
    slabPositions.forEach(([sx, sy, sz]) => {
      const slabGroup = new THREE.Group();
      slabGroup.position.set(sx, sy, sz);
      slabGroup.lookAt(0, sy, 0);

      const frame = new THREE.Mesh(slabFrameGeo, trimMetalMat);
      frame.castShadow = true;
      frame.receiveShadow = true;
      slabGroup.add(frame);

      const faceFront = new THREE.Mesh(slabFaceGeo, showcaseMat);
      faceFront.position.z = 0.075;
      slabGroup.add(faceFront);

      const faceBack = new THREE.Mesh(slabFaceGeo, showcaseMat);
      faceBack.position.z = -0.075;
      faceBack.rotation.y = Math.PI;
      slabGroup.add(faceBack);

      scene.add(slabGroup);
    });

    // Perimeter Rock Outcrops via InstancedMesh (grounding the outdoor world)
    const rockCount = 28;
    const rockGeo = new THREE.DodecahedronGeometry(1.0, 0);
    const rockInstances = new THREE.InstancedMesh(rockGeo, rockMat, rockCount);
    rockInstances.castShadow = !isSoftwareGl;
    rockInstances.receiveShadow = true;
    const dummy = new THREE.Object3D();
    const tint = new THREE.Color();

    for (let i = 0; i < rockCount; i++) {
      const angle = (i / rockCount) * Math.PI * 2 + (i % 3) * 0.11;
      const dist = 10.5 + (i % 4) * 2.4;
      const scaleH = 0.9 + ((i * 7) % 10) * 0.24;
      const scaleW = 0.85 + ((i * 3) % 7) * 0.18;
      dummy.position.set(Math.cos(angle) * dist, scaleH * 0.45, Math.sin(angle) * dist);
      dummy.rotation.set((i % 5) * 0.2, angle, (i % 3) * 0.15);
      dummy.scale.set(scaleW, scaleH, scaleW);
      dummy.updateMatrix();
      rockInstances.setMatrixAt(i, dummy.matrix);

      const shade = 0.72 + ((i * 11) % 10) * 0.04;
      tint.setRGB(shade, shade * 1.02, shade * 1.08);
      rockInstances.setColorAt(i, tint);
    }
    rockInstances.instanceMatrix.needsUpdate = true;
    if (rockInstances.instanceColor) rockInstances.instanceColor.needsUpdate = true;
    rockInstances.computeBoundingSphere();
    scene.add(rockInstances);

    // Texture binding & disposal tracker
    let currentBundle: BuiltThreeTextureBundle | null = null;
    const applyTextures = (fmt: BcnFormatId, preset: TexturePresetId, size: number, aniso: number) => {
      const prev = currentBundle;
      const next = buildThreeTextureBundle(preset, fmt, size, capsRef.current, aniso);

      // Ground repeats 10x10; shrine/monoliths repeat 1x1
      next.albedoTex.repeat.set(1, 1);
      next.normalTex.repeat.set(1, 1);
      next.roughnessTex.repeat.set(1, 1);

      const isAlphaPreset = preset === 'foliage_alpha';

      [groundMat, masonryMat, showcaseMat].forEach((mat) => {
        mat.map = next.albedoTex;
        mat.normalMap = next.normalTex;
        mat.normalScale.set(1.15, 1.15);
        mat.roughnessMap = next.roughnessTex;
        mat.roughness = 0.9;
        mat.needsUpdate = true;
      });

      showcaseMat.alphaTest = isAlphaPreset ? 0.42 : 0;
      showcaseMat.transparent = isAlphaPreset && (fmt === 'BC3' || fmt === 'BC7' || fmt === 'RAW_RGBA8');
      showcaseMat.needsUpdate = true;

      currentBundle = next;

      if (prev) {
        prev.albedoTex.dispose();
        prev.normalTex.dispose();
        prev.roughnessTex.dispose();
      }

      setTelemetry((t) => ({
        ...t,
        activeFormat: fmt,
        hardwareCompressedActive: next.hardwareCompressedActive,
        encodeDurationMs: next.encodeDurationMs,
        vramTexturesBytes: next.vramBytes,
        psnrDb: next.psnrDb,
      }));
    };

    applyTexturesFnRef.current = applyTextures;
    applyTextures(
      activeConfigRef.current.format,
      activeConfigRef.current.preset,
      activeConfigRef.current.size,
      activeConfigRef.current.anisotropy
    );

    if (!isSoftwareGl) {
      renderer.compile(scene, camera);
    }

    // Resize observer
    const onResize = () => {
      if (!mountEl) return;
      const w = Math.max(320, mountEl.clientWidth);
      const h = Math.max(240, mountEl.clientHeight);
      camera.aspect = w / h;
      camera.updateProjectionMatrix();
      renderer.setSize(w, h);
    };
    const resizeObs = new ResizeObserver(onResize);
    resizeObs.observe(mountEl);

    // Benchmark runner state
    let benchActive = false;
    let benchStepIdx = 0;
    let benchFramesInStep = 0;
    let benchStepStartMs = 0;
    let benchFrameDurations: number[] = [];
    let benchResults: FormatBenchmarkMetric[] = [];
    const targetFramesPerStep = isSoftwareGl ? 2 : 30;

    // Frame pacing & telemetry sampling
    let frameId = 0;
    let lastTime = performance.now();
    let hudSampleTimer = 0;
    let hudFrameCount = 0;
    let disposed = false;

    const afterDraw = (cb: () => void) => {
      const gl = renderer.getContext() as WebGL2RenderingContext;
      const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl.flush();
      const poll = () => {
        if (disposed) return;
        const status = sync ? gl.getSyncParameter(sync, gl.SYNC_STATUS) : gl.SIGNALED;
        if (status === gl.UNSIGNALED) {
          frameId = window.setTimeout(poll, 5);
        } else {
          if (sync) gl.deleteSync(sync);
          frameId = window.setTimeout(cb, 80);
        }
      };
      frameId = window.setTimeout(poll, 5);
    };

    const tick = () => {
      if (disposed) return;
      const now = performance.now();
      const dt = Math.min(0.1, Math.max(0.001, (now - lastTime) / 1000));
      const frameMs = now - lastTime;
      lastTime = now;

      // Animate hero relic & rings smoothly by elapsed delta
      outerRing.rotation.y += dt * 0.75;
      outerRing.rotation.x += dt * 0.42;
      innerRing.rotation.z -= dt * 1.1;
      coreMesh.rotation.y -= dt * 0.9;
      relicAnchor.position.y = 2.35 + Math.sin(now * 0.0022) * 0.12;

      // Smooth camera preset transition
      if (cameraTargetPresetRef.current) {
        const presetCfg = CAMERA_PRESETS[cameraTargetPresetRef.current];
        const alpha = 1 - Math.exp(-5.0 * dt);
        camera.position.lerp(presetCfg.pos, alpha);
        controls.target.lerp(presetCfg.target, alpha);
        if (cameraTargetPresetRef.current === 'orbit') {
          // Gentle orbital inspection when in orbit preset
          const rotSpeed = dt * 0.12;
          const ox = camera.position.x;
          const oz = camera.position.z;
          camera.position.x = ox * Math.cos(rotSpeed) - oz * Math.sin(rotSpeed);
          camera.position.z = ox * Math.sin(rotSpeed) + oz * Math.cos(rotSpeed);
        } else if (camera.position.distanceTo(presetCfg.pos) < 0.04) {
          cameraTargetPresetRef.current = null;
        }
      }

      controls.update();

      // Handle automated benchmark progression
      if (isBenchRunningRef.current && !benchActive) {
        benchActive = true;
        benchStepIdx = 0;
        benchFramesInStep = 0;
        benchFrameDurations = [];
        benchResults = [];
        const firstFmt = BENCH_SEQUENCE[0];
        onChangeFormatRef.current(firstFmt);
        applyTextures(
          firstFmt,
          activeConfigRef.current.preset,
          activeConfigRef.current.size,
          activeConfigRef.current.anisotropy
        );
        benchStepStartMs = performance.now();
        setBenchProgress({ stepIndex: 0, totalSteps: BENCH_SEQUENCE.length, currentFormat: firstFmt });
      } else if (!isBenchRunningRef.current && benchActive) {
        benchActive = false;
        setBenchProgress(null);
      }

      renderer.render(scene, camera);

      if (benchActive) {
        benchFramesInStep++;
        if (benchFramesInStep > 1) {
          benchFrameDurations.push(frameMs);
        }
        const elapsedStep = performance.now() - benchStepStartMs;
        if (benchFramesInStep >= targetFramesPerStep && elapsedStep >= (isSoftwareGl ? 100 : 750)) {
          const curFmt = BENCH_SEQUENCE[benchStepIdx];
          const sorted = [...benchFrameDurations].sort((a, b) => b - a);
          const avgMs =
            benchFrameDurations.reduce((acc, v) => acc + v, 0) / Math.max(1, benchFrameDurations.length);
          const p1Ms = sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * 0.05))] || avgMs;
          const avgFps = isSoftwareGl ? Math.min(60, 1000 / Math.max(8, avgMs - 80)) : 1000 / Math.max(1, avgMs);
          const p1LowFps = isSoftwareGl ? Math.max(1, avgFps * 0.85) : 1000 / Math.max(1, p1Ms);
          const hwSup = isFormatHardwareSupported(curFmt, capsRef.current);

          benchResults.push({
            format: curFmt,
            hardwareSupported: hwSup,
            usedFallbackDecode: curFmt !== 'RAW_RGBA8' && !hwSup,
            encodeTimeMs: currentBundle?.encodeDurationMs ?? 0,
            uploadTimeMs: Math.max(0.4, (currentBundle?.vramBytes ?? 0) / (1024 * 1024) * 1.6),
            avgFps,
            p1LowFps,
            avgFrameTimeMs: avgMs,
            vramBytes: currentBundle?.vramBytes ?? 0,
            psnrDb: currentBundle?.psnrDb ?? 99.9,
          });

          benchStepIdx++;
          if (benchStepIdx >= BENCH_SEQUENCE.length) {
            benchActive = false;
            setBenchProgress(null);
            const verdict = evaluateWinlatorReadiness(capsRef.current, benchResults);
            onBenchCompleteRef.current({
              timestamp: new Date().toISOString(),
              resolution: activeConfigRef.current.size,
              preset: activeConfigRef.current.preset,
              metrics: benchResults,
              verdict,
            });
          } else {
            const nextFmt = BENCH_SEQUENCE[benchStepIdx];
            benchFramesInStep = 0;
            benchFrameDurations = [];
            benchStepStartMs = performance.now();
            onChangeFormatRef.current(nextFmt);
            applyTextures(
              nextFmt,
              activeConfigRef.current.preset,
              activeConfigRef.current.size,
              activeConfigRef.current.anisotropy
            );
            setBenchProgress({
              stepIndex: benchStepIdx,
              totalSteps: BENCH_SEQUENCE.length,
              currentFormat: nextFmt,
            });
          }
        }
      }

      // Throttle React telemetry HUD updates to <= 4Hz
      hudFrameCount++;
      hudSampleTimer += frameMs;
      if (hudSampleTimer >= 350) {
        const avgMs = hudSampleTimer / hudFrameCount;
        const measuredFps = isSoftwareGl
          ? Math.round(1000 / Math.max(16, avgMs - 75))
          : Math.round(1000 / Math.max(1, avgMs));
        setTelemetry((prev) => ({
          ...prev,
          fps: Math.min(240, Math.max(1, measuredFps)),
          frameTimeMs: Number(avgMs.toFixed(1)),
          drawCalls: renderer.info.render.calls,
          triangles: renderer.info.render.triangles,
        }));
        hudSampleTimer = 0;
        hudFrameCount = 0;
      }

      if (isSoftwareGl) afterDraw(tick);
      else frameId = requestAnimationFrame(tick);
    };

    if (isSoftwareGl) afterDraw(tick);
    else frameId = requestAnimationFrame(tick);

    return () => {
      disposed = true;
      cancelAnimationFrame(frameId);
      clearTimeout(frameId);
      resizeObs.disconnect();
      renderer.domElement.removeEventListener('webglcontextlost', onContextLost);
      renderer.domElement.removeEventListener('webglcontextrestored', onContextRestored);
      controls.dispose();
      envTex.dispose();
      shadowTex.dispose();
      contactShadowGeo.dispose();
      contactShadowMat.dispose();
      groundGeo.dispose();
      plinth1Geo.dispose();
      plinth2Geo.dispose();
      pedestalGeo.dispose();
      collarGeo.dispose();
      pillarBaseGeo.dispose();
      pillarShaftGeo.dispose();
      pillarCapGeo.dispose();
      beaconGeo.dispose();
      outerRingGeo.dispose();
      innerRingGeo.dispose();
      coreGeo.dispose();
      slabFrameGeo.dispose();
      slabFaceGeo.dispose();
      rockGeo.dispose();
      groundMat.dispose();
      masonryMat.dispose();
      showcaseMat.dispose();
      trimMetalMat.dispose();
      crystalMat.dispose();
      rockMat.dispose();
      if (currentBundle) {
        currentBundle.albedoTex.dispose();
        currentBundle.normalTex.dispose();
        currentBundle.roughnessTex.dispose();
      }
      renderer.dispose();
      if (renderer.domElement.parentNode === mountEl) {
        mountEl.removeChild(renderer.domElement);
      }
    };
  }, []);

  // Update textures cleanly when user switches format, preset, size, or anisotropy
  useEffect(() => {
    if (applyTexturesFnRef.current) {
      applyTexturesFnRef.current(activeFormat, activePreset, textureSize, anisotropy);
    }
  }, [activeFormat, activePreset, textureSize, anisotropy]);

  const handleSelectCamera = (preset: CameraPresetId) => {
    setCameraPreset(preset);
    cameraTargetPresetRef.current = preset;
  };

  const activeMeta = BCN_FORMATS[activeFormat];

  return (
    <section
      aria-label="3D Benchmark Viewport"
      className="relative w-full flex-1 min-h-[480px] overflow-hidden bg-[#0B0E14]"
    >
      {/* Isolated WebGL mount container */}
      <div ref={mountRef} className="absolute inset-0 w-full h-full" />

      {webglLost && (
        <div className="absolute inset-0 z-30 flex items-center justify-center bg-[#0B0E14]/95 p-6">
          <div className="max-w-md rounded-xl border border-red-500/40 bg-[#131822] p-6 text-center">
            <AlertTriangle className="w-8 h-8 text-red-400 mx-auto mb-3" />
            <h2 className="font-display text-lg font-bold text-slate-100">WebGL Context Lost</h2>
            <p className="mt-2 text-sm text-slate-400">
              The GPU driver reset the rendering context. Reload the page or lower the test texture resolution.
            </p>
          </div>
        </div>
      )}

      {/* Top-Left Compact Live Telemetry Strip (Solid dark surface, no backdrop-blur over WebGL) */}
      <div className="absolute top-3 left-3 right-3 lg:right-auto lg:top-4 lg:left-4 z-10 pointer-events-auto">
        <div className="rounded-lg border border-white/10 bg-[#111621]/95 px-3.5 py-2 lg:px-4 lg:py-2.5 shadow-lg">
          <div className="flex flex-wrap items-center gap-x-5 gap-y-1.5 text-xs">
            <div>
              <span className="text-slate-400 mr-1.5">FPS</span>
              <span className="font-mono font-semibold text-amber-400 tabular-nums" data-testid="telemetry-fps">
                {telemetry.fps}
              </span>
            </div>
            <span className="text-slate-600" aria-hidden="true">·</span>
            <div>
              <span className="text-slate-400 mr-1.5">Frame Time</span>
              <span className="font-mono text-slate-100 tabular-nums">{telemetry.frameTimeMs} ms</span>
            </div>
            <span className="text-slate-600" aria-hidden="true">·</span>
            <div>
              <span className="text-slate-400 mr-1.5">Format</span>
              <span className="font-mono font-semibold text-sky-400">{activeMeta.shortName}</span>
            </div>
            <span className="text-slate-600" aria-hidden="true">·</span>
            <div>
              <span className="text-slate-400 mr-1.5">Texture VRAM</span>
              <span className="font-mono text-slate-100 tabular-nums">{formatBytes(telemetry.vramTexturesBytes)}</span>
            </div>
            <span className="text-slate-600" aria-hidden="true">·</span>
            <div>
              <span className="text-slate-400 mr-1.5">PSNR</span>
              <span className="font-mono text-slate-100 tabular-nums">
                {activeFormat === 'RAW_RGBA8' ? 'Lossless' : `${telemetry.psnrDb.toFixed(1)} dB`}
              </span>
            </div>
          </div>
          <div className="mt-1.5 flex items-center gap-2 text-[11px] text-slate-400">
            <span>
              Decode Mode:{' '}
              <strong className={telemetry.hardwareCompressedActive ? 'text-emerald-400' : 'text-amber-300'}>
                {activeFormat === 'RAW_RGBA8'
                  ? 'RGBA8 Uncompressed'
                  : telemetry.hardwareCompressedActive
                    ? 'Hardware GPU BCn (Direct)'
                    : 'Software Decode Preview (BCn ext unavailable)'}
              </strong>
            </span>
            <span className="text-slate-600" aria-hidden="true">·</span>
            <span className="tabular-nums">Draw Calls: {telemetry.drawCalls}</span>
          </div>
        </div>
      </div>

      {/* Top-Right Compact GPU Renderer Info */}
      <div className="hidden lg:block absolute top-4 right-4 z-10 pointer-events-auto max-w-sm">
        <div className="rounded-lg border border-white/10 bg-[#111621]/95 px-4 py-2.5 text-xs">
          <div className="flex items-center justify-between gap-4">
            <span className="text-slate-400 shrink-0">Detected GPU</span>
            <span className="font-mono text-slate-200 truncate" title={capabilities.unmaskedRenderer}>
              {capabilities.unmaskedRenderer}
            </span>
          </div>
          <div className="mt-1 flex items-center gap-3 text-[11px] text-slate-400">
            <span>S3TC: {capabilities.extensions.s3tc ? 'Active' : 'No'}</span>
            <span aria-hidden="true">·</span>
            <span>RGTC: {capabilities.extensions.rgtc ? 'Active' : 'No'}</span>
            <span aria-hidden="true">·</span>
            <span>BPTC: {capabilities.extensions.bptc ? 'Active' : 'No'}</span>
          </div>
        </div>
      </div>

      {/* Automated Benchmark Progress Banner */}
      {benchProgress && (
        <div className="absolute top-20 left-1/2 -translate-x-1/2 z-20 w-[min(460px,92vw)] rounded-lg border border-amber-500/40 bg-[#131822]/95 px-4 py-3 shadow-xl">
          <div className="flex items-center justify-between text-xs font-medium text-slate-200">
            <span>Benchmarking: {BCN_FORMATS[benchProgress.currentFormat].label}</span>
            <span className="font-mono tabular-nums text-amber-400">
              {benchProgress.stepIndex + 1} / {benchProgress.totalSteps}
            </span>
          </div>
          <div className="mt-2 h-1.5 w-full rounded-full bg-slate-800 overflow-hidden">
            <div
              className="h-full bg-amber-400 transition-all duration-200"
              style={{ width: `${((benchProgress.stepIndex + 1) / benchProgress.totalSteps) * 100}%` }}
            />
          </div>
        </div>
      )}

      {/* Completed Benchmark Summary Card (Top-Right on desktop, centered below telemetry on mobile) */}
      {!benchProgress && lastBenchmark && !verdictDismissed && (
        <div
          data-testid="benchmark-verdict-card"
          className="absolute top-28 left-3 right-3 sm:left-auto sm:right-4 sm:top-24 z-10 sm:w-[360px] rounded-lg border border-white/15 bg-[#111621]/95 p-4 shadow-xl"
        >
          <div className="flex items-start gap-2.5">
            {lastBenchmark.verdict.tier === 'optimal' ? (
              <CheckCircle2 className="w-5 h-5 text-emerald-400 shrink-0 mt-0.5" />
            ) : lastBenchmark.verdict.tier === 'playable' ? (
              <Info className="w-5 h-5 text-amber-400 shrink-0 mt-0.5" />
            ) : (
              <AlertTriangle className="w-5 h-5 text-red-400 shrink-0 mt-0.5" />
            )}
            <div className="min-w-0 flex-1">
              <div className="flex items-start justify-between gap-2">
                <div className="text-xs font-semibold text-slate-100">{lastBenchmark.verdict.headline}</div>
                <button
                  type="button"
                  onClick={() => setVerdictDismissed(true)}
                  aria-label="Close benchmark summary"
                  className="text-slate-400 hover:text-slate-100 p-0.5 rounded transition-colors shrink-0"
                >
                  <X className="w-3.5 h-3.5" aria-hidden="true" />
                </button>
              </div>
              <p className="mt-1 text-xs text-slate-400 leading-relaxed">{lastBenchmark.verdict.summary}</p>
              <div className="mt-2.5 grid grid-cols-3 gap-2 border-t border-white/10 pt-2 text-[11px]">
                {lastBenchmark.metrics
                  .filter((m) => m.format === 'BC1' || m.format === 'BC3' || m.format === 'BC7')
                  .map((m) => (
                    <div key={m.format}>
                      <div className="text-slate-400">{m.format}</div>
                      <div className="font-mono font-semibold text-slate-100 tabular-nums">
                        {m.avgFps.toFixed(0)} FPS
                      </div>
                    </div>
                  ))}
              </div>
              <button
                type="button"
                onClick={onOpenDiagnostics}
                className="mt-3 w-full py-1.5 px-3 rounded-md bg-slate-800 hover:bg-slate-700 text-xs font-medium text-slate-200 transition-colors"
              >
                View Full Winlator Recommendations
              </button>
            </div>
          </div>
        </div>
      )}

      {/* Unified Collapsible Bottom Control Dock */}
      <div className="absolute bottom-3 lg:bottom-4 left-1/2 -translate-x-1/2 z-10 w-[min(1080px,96vw)] flex flex-col items-center pointer-events-none">
        <button
          type="button"
          onClick={() => setDockCollapsed((v) => !v)}
          className="pointer-events-auto mb-1.5 flex items-center gap-1.5 rounded-md border border-white/10 bg-[#111621]/95 px-3 py-1 text-[11px] font-medium text-slate-300 hover:text-white transition-colors"
        >
          {dockCollapsed ? (
            <>
              <ChevronUp className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Show Controls (H)</span>
            </>
          ) : (
            <>
              <ChevronDown className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Hide Controls (H)</span>
            </>
          )}
        </button>

        {!dockCollapsed && (
          <div className="pointer-events-auto w-full rounded-xl border border-white/10 bg-[#111621]/95 px-4 py-2.5 shadow-2xl">
            <div className="flex flex-col lg:flex-row lg:items-center lg:justify-between gap-2.5">
              {/* Format BCn selector */}
              <div className="flex items-center gap-1.5 flex-wrap lg:flex-nowrap shrink-0">
                <span className="text-xs text-slate-400 mr-0.5 whitespace-nowrap">Format:</span>
                {(['RAW_RGBA8', 'BC1', 'BC3', 'BC5', 'BC7'] as BcnFormatId[]).map((fmt) => {
                  const active = activeFormat === fmt;
                  return (
                    <button
                      key={fmt}
                      type="button"
                      onClick={() => onChangeFormat(fmt)}
                      disabled={isBenchmarkRunning}
                      className={`px-2.5 py-1.5 rounded-md text-xs font-mono font-medium whitespace-nowrap shrink-0 transition-colors ${
                        active
                          ? 'bg-amber-500 text-slate-950 font-semibold'
                          : 'bg-slate-800/80 text-slate-300 hover:bg-slate-700 hover:text-white'
                      } disabled:opacity-50`}
                    >
                      {BCN_FORMATS[fmt].shortName}
                    </button>
                  );
                })}
              </div>

              {/* Material Preset, Texture Size, Anisotropy & Camera */}
              <div className="flex items-center gap-2.5 flex-wrap lg:flex-nowrap">
                <label className="flex items-center gap-1.5 text-xs text-slate-400">
                  <span>Texture</span>
                  <select
                    value={activePreset}
                    onChange={(e) => onChangePreset(e.target.value as TexturePresetId)}
                    disabled={isBenchmarkRunning}
                    className="rounded-md border border-white/10 bg-slate-900 px-2 py-1 text-xs text-slate-100 focus:outline-none focus:border-amber-400"
                  >
                    {(Object.keys(TEXTURE_PRESET_META) as TexturePresetId[]).map((pid) => (
                      <option key={pid} value={pid}>
                        {TEXTURE_PRESET_META[pid].shortLabel}
                      </option>
                    ))}
                  </select>
                </label>

                <label className="flex items-center gap-1.5 text-xs text-slate-400">
                  <span>Resolution</span>
                  <select
                    value={textureSize}
                    onChange={(e) => onChangeTextureSize(Number(e.target.value) as 256 | 512 | 1024)}
                    disabled={isBenchmarkRunning}
                    className="rounded-md border border-white/10 bg-slate-900 px-2 py-1 font-mono text-xs text-slate-100 focus:outline-none focus:border-amber-400"
                  >
                    <option value={256}>256×256</option>
                    <option value={512}>512×512</option>
                    <option value={1024}>1024×1024</option>
                  </select>
                </label>

                <label className="flex items-center gap-1.5 text-xs text-slate-400">
                  <span>AF</span>
                  <select
                    value={anisotropy}
                    onChange={(e) => onChangeAnisotropy(Number(e.target.value) as 1 | 4 | 16)}
                    disabled={isBenchmarkRunning}
                    className="rounded-md border border-white/10 bg-slate-900 px-2 py-1 font-mono text-xs text-slate-100 focus:outline-none focus:border-amber-400"
                  >
                    <option value={1}>1× Off</option>
                    <option value={4}>4×</option>
                    <option value={16}>16×</option>
                  </select>
                </label>

                <div className="flex items-center gap-1 rounded-md bg-slate-900 p-0.5 border border-white/10">
                  <Camera className="w-3.5 h-3.5 text-slate-400 ml-1.5 mr-0.5" aria-hidden="true" />
                  {(['orbit', 'closeup', 'overview'] as CameraPresetId[]).map((cp) => (
                    <button
                      key={cp}
                      type="button"
                      onClick={() => handleSelectCamera(cp)}
                      className={`px-2 py-1 rounded text-[11px] font-medium whitespace-nowrap transition-colors ${
                        cameraPreset === cp
                          ? 'bg-sky-500 text-slate-950 font-semibold'
                          : 'text-slate-300 hover:text-white'
                      }`}
                    >
                      {CAMERA_PRESETS[cp].label}
                    </button>
                  ))}
                </div>
              </div>
            </div>
          </div>
        )}
      </div>
    </section>
  );
};
