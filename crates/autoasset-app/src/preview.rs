//! The live 3D preview. GPUI exposes no hook to draw into its own wgpu frame, so the preview
//! renders offscreen on a second wgpu device, reads the pixels back and hands them to GPUI as an
//! image (about 1.5 ms a frame for a typical low-poly model).
//!
//! The device lives on its own thread. The UI sends the latest request (scene, camera, size);
//! older requests that haven't started are dropped, so dragging never queues frames.

use autoasset_render::Scene;
use futures::channel::mpsc::UnboundedSender;
use gpui_kit::RenderImage;
use parking_lot::{Condvar, Mutex};
use std::sync::Arc;
use wgpu::util::DeviceExt;

/// Where the camera looks from. Angles in degrees; `zoom` 1 frames the whole model.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Camera {
    pub yaw: f32,
    pub pitch: f32,
    pub zoom: f32,
}

impl Default for Camera {
    /// The angle the thumbnails are rendered from.
    fn default() -> Self {
        Self {
            yaw: autoasset_render::YAW_DEG,
            pitch: autoasset_render::PITCH_DEG,
            zoom: 1.0,
        }
    }
}

impl Camera {
    pub fn orbit(&mut self, dx: f32, dy: f32) {
        self.yaw = (self.yaw - dx * 0.5).rem_euclid(360.0);
        self.pitch = (self.pitch + dy * 0.5).clamp(-89.0, 89.0);
    }

    pub fn zoom_by(&mut self, steps: f32) {
        self.zoom = (self.zoom * 1.1f32.powf(steps)).clamp(0.3, 8.0);
    }
}

pub struct Request {
    /// Identifies the scene, so the GPU buffers are rebuilt only when it changes.
    pub key: u64,
    pub scene: Arc<Scene>,
    pub camera: Camera,
    pub width: u32,
    pub height: u32,
    /// Echoed back with the frame.
    pub token: u64,
}

/// The inspector's preview, as the UI sees it.
#[derive(Default)]
pub struct View {
    /// The model asset being shown.
    pub asset: Option<String>,
    pub scene: Option<(u64, Arc<Scene>)>,
    pub camera: Camera,
    pub image: Option<Arc<RenderImage>>,
    /// Frames replaced since the last paint, to free from GPUI's atlas.
    pub retired: Vec<Arc<RenderImage>>,
    pub token: u64,
    pub drag: Option<gpui_kit::Point<gpui_kit::Pixels>>,
    /// The model couldn't be opened: keep showing its thumbnail.
    pub failed: bool,
}

impl View {
    /// Forget the current model.
    pub fn clear(&mut self) {
        self.retired.extend(self.image.take());
        self.asset = None;
        self.scene = None;
        self.camera = Camera::default();
        self.token += 1;
        self.drag = None;
        self.failed = false;
    }
}

pub struct Frame {
    pub token: u64,
    pub image: Arc<RenderImage>,
}

#[derive(Default)]
struct Slot {
    next: Option<Request>,
}

/// The handle the UI keeps. Dropping it ends the render thread.
pub struct Renderer {
    slot: Arc<(Mutex<Slot>, Condvar)>,
}

impl Renderer {
    pub fn new(out: UnboundedSender<Frame>) -> Self {
        let slot = Arc::new((Mutex::new(Slot::default()), Condvar::new()));
        let shared = Arc::downgrade(&slot);
        std::thread::Builder::new()
            .name("preview".into())
            .spawn(move || run(shared, out))
            .expect("preview thread");
        Self { slot }
    }

    pub fn request(&self, r: Request) {
        self.slot.0.lock().next = Some(r);
        self.slot.1.notify_one();
    }
}

fn run(slot: std::sync::Weak<(Mutex<Slot>, Condvar)>, out: UnboundedSender<Frame>) {
    let mut gpu: Option<Gpu> = None;
    let mut failed = false;
    loop {
        let req = {
            let Some(slot) = slot.upgrade() else { return };
            let mut g = slot.0.lock();
            while g.next.is_none() {
                // Wake now and then to notice the handle was dropped.
                slot.1.wait_for(&mut g, std::time::Duration::from_secs(2));
                if std::sync::Arc::strong_count(&slot) == 1 {
                    return;
                }
            }
            g.next.take().expect("checked")
        };
        if failed {
            continue;
        }
        if gpu.is_none() {
            match Gpu::new() {
                Some(g) => gpu = Some(g),
                None => {
                    eprintln!("autoasset-app: no GPU adapter for the 3D preview");
                    failed = true;
                    continue;
                }
            }
        }
        let g = gpu.as_mut().expect("set");
        let image = g.render(&req);
        if out
            .unbounded_send(Frame {
                token: req.token,
                image: Arc::new(image),
            })
            .is_err()
        {
            return;
        }
    }
}

const COLOR: wgpu::TextureFormat = wgpu::TextureFormat::Bgra8Unorm;
const DEPTH: wgpu::TextureFormat = wgpu::TextureFormat::Depth32Float;
const SAMPLES: u32 = 4;

#[repr(C)]
#[derive(Clone, Copy)]
struct Vertex {
    pos: [f32; 3],
    normal: [f32; 3],
    uv: [f32; 2],
    color: [u8; 4],
}

struct Mesh {
    key: u64,
    vb: wgpu::Buffer,
    ib: wgpu::Buffer,
    /// One bind group per material.
    materials: Vec<wgpu::BindGroup>,
    draws: Vec<(u32, u32, u32)>,
    center: [f32; 3],
    radius: f32,
    /// Half the bounding box's size on each axis.
    half: [f32; 3],
}

struct Target {
    w: u32,
    h: u32,
    msaa: wgpu::TextureView,
    resolve: wgpu::Texture,
    depth: wgpu::TextureView,
    readback: wgpu::Buffer,
}

struct Gpu {
    device: wgpu::Device,
    queue: wgpu::Queue,
    pipeline: wgpu::RenderPipeline,
    material_layout: wgpu::BindGroupLayout,
    frame_uniforms: wgpu::Buffer,
    frame_group: wgpu::BindGroup,
    sampler: wgpu::Sampler,
    white: wgpu::TextureView,
    mesh: Option<Mesh>,
    target: Option<Target>,
}

/// Same light as the CPU thumbnails (`autoasset-render`'s raster.rs), so the preview opens looking
/// like the tile you clicked. Colours stay sRGB-encoded throughout, as they do there.
const WGSL: &str = r#"
struct Frame { vp: mat4x4<f32>, eye: vec4<f32>, key: vec4<f32>, fill: vec4<f32>, up: vec4<f32> };
@group(0) @binding(0) var<uniform> f: Frame;
struct Material { color: vec4<f32>, flags: vec4<f32> };
@group(1) @binding(0) var<uniform> m: Material;
@group(1) @binding(1) var tex: texture_2d<f32>;
@group(1) @binding(2) var samp: sampler;

struct VIn {
  @location(0) pos: vec3<f32>,
  @location(1) n: vec3<f32>,
  @location(2) uv: vec2<f32>,
  @location(3) col: vec4<f32>,
};
struct VOut {
  @builtin(position) clip: vec4<f32>,
  @location(0) world: vec3<f32>,
  @location(1) n: vec3<f32>,
  @location(2) uv: vec2<f32>,
  @location(3) col: vec4<f32>,
};

@vertex fn vs(v: VIn) -> VOut {
  var o: VOut;
  o.clip = f.vp * vec4<f32>(v.pos, 1.0);
  o.world = v.pos;
  o.n = v.n;
  o.uv = v.uv;
  o.col = v.col;
  return o;
}

@fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
  let face = normalize(cross(dpdx(i.world), dpdy(i.world)));
  let t = textureSample(tex, samp, i.uv);
  var albedo = m.color * i.col;
  if (m.flags.x > 0.5) {
    if (m.flags.y > 0.5) { albedo.a = albedo.a * t.a; } else { albedo = albedo * t; }
  }
  if (m.flags.z >= 0.0 && albedo.a < m.flags.z) { discard; }
  var n = face;
  if (length(i.n) > 0.01) { n = normalize(i.n); }
  let to_eye = normalize(f.eye.xyz - i.world);
  if (dot(face, to_eye) < 0.0) { n = -n; }
  let sky = 0.5 + 0.5 * dot(n, f.up.xyz);
  let light = 0.30 + 0.14 * sky + 0.62 * max(dot(n, f.key.xyz), 0.0) + 0.12 * max(dot(n, f.fill.xyz), 0.0);
  return vec4<f32>(clamp(albedo.rgb * light, vec3<f32>(0.0), vec3<f32>(1.0)), 1.0);
}
"#;

impl Gpu {
    fn new() -> Option<Self> {
        let instance =
            wgpu::Instance::new(wgpu::InstanceDescriptor::new_without_display_handle_from_env());
        let adapter = futures::executor::block_on(
            instance.request_adapter(&wgpu::RequestAdapterOptions::default()),
        )
        .ok()?;
        let (device, queue) =
            futures::executor::block_on(adapter.request_device(&wgpu::DeviceDescriptor::default()))
                .ok()?;
        let module = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("preview"),
            source: wgpu::ShaderSource::Wgsl(WGSL.into()),
        });
        let uniform = |binding, visibility| wgpu::BindGroupLayoutEntry {
            binding,
            visibility,
            ty: wgpu::BindingType::Buffer {
                ty: wgpu::BufferBindingType::Uniform,
                has_dynamic_offset: false,
                min_binding_size: None,
            },
            count: None,
        };
        let frame_layout = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: None,
            entries: &[uniform(0, wgpu::ShaderStages::VERTEX_FRAGMENT)],
        });
        let material_layout = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: None,
            entries: &[
                uniform(0, wgpu::ShaderStages::FRAGMENT),
                wgpu::BindGroupLayoutEntry {
                    binding: 1,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Texture {
                        sample_type: wgpu::TextureSampleType::Float { filterable: true },
                        view_dimension: wgpu::TextureViewDimension::D2,
                        multisampled: false,
                    },
                    count: None,
                },
                wgpu::BindGroupLayoutEntry {
                    binding: 2,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Sampler(wgpu::SamplerBindingType::Filtering),
                    count: None,
                },
            ],
        });
        let layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: None,
            bind_group_layouts: &[Some(&frame_layout), Some(&material_layout)],
            immediate_size: 0,
        });
        let pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("preview"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &module,
                entry_point: Some("vs"),
                compilation_options: Default::default(),
                buffers: &[Some(wgpu::VertexBufferLayout {
                    array_stride: std::mem::size_of::<Vertex>() as u64,
                    step_mode: wgpu::VertexStepMode::Vertex,
                    attributes: &wgpu::vertex_attr_array![0 => Float32x3, 1 => Float32x3, 2 => Float32x2, 3 => Unorm8x4],
                })],
            },
            fragment: Some(wgpu::FragmentState {
                module: &module,
                entry_point: Some("fs"),
                compilation_options: Default::default(),
                targets: &[Some(wgpu::ColorTargetState { format: COLOR, blend: None, write_mask: wgpu::ColorWrites::ALL })],
            }),
            primitive: wgpu::PrimitiveState { cull_mode: None, ..Default::default() },
            depth_stencil: Some(wgpu::DepthStencilState {
                format: DEPTH,
                depth_write_enabled: Some(true),
                depth_compare: Some(wgpu::CompareFunction::Less),
                stencil: Default::default(),
                bias: Default::default(),
            }),
            multisample: wgpu::MultisampleState { count: SAMPLES, ..Default::default() },
            multiview_mask: None,
            cache: None,
        });
        let frame_uniforms = device.create_buffer(&wgpu::BufferDescriptor {
            label: None,
            size: FRAME_BYTES as u64,
            usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let frame_group = device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: None,
            layout: &frame_layout,
            entries: &[wgpu::BindGroupEntry {
                binding: 0,
                resource: frame_uniforms.as_entire_binding(),
            }],
        });
        // Nearest texels, like the thumbnails: most of these packs are low-poly with palette textures.
        let sampler = device.create_sampler(&wgpu::SamplerDescriptor {
            address_mode_u: wgpu::AddressMode::Repeat,
            address_mode_v: wgpu::AddressMode::Repeat,
            ..Default::default()
        });
        let white = texture(&device, &queue, 1, 1, &[255; 4]);
        Some(Self {
            device,
            queue,
            pipeline,
            material_layout,
            frame_uniforms,
            frame_group,
            sampler,
            white,
            mesh: None,
            target: None,
        })
    }

    fn upload(&mut self, key: u64, scene: &Scene) -> Mesh {
        let n = scene.positions.len();
        let vertices: Vec<Vertex> = (0..n)
            .map(|i| Vertex {
                pos: scene.positions[i],
                normal: scene.normals.get(i).copied().unwrap_or([0.0; 3]),
                uv: scene.uvs.get(i).copied().unwrap_or([0.0; 2]),
                color: scene.colors.get(i).copied().unwrap_or([255; 4]),
            })
            .collect();
        let vb = self
            .device
            .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: None,
                contents: as_bytes(&vertices),
                usage: wgpu::BufferUsages::VERTEX,
            });
        let indices = if scene.indices.is_empty() {
            vec![0u32; 3]
        } else {
            scene.indices.clone()
        };
        let ib = self
            .device
            .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: None,
                contents: as_bytes(&indices),
                usage: wgpu::BufferUsages::INDEX,
            });
        let textures: Vec<wgpu::TextureView> = scene
            .textures
            .iter()
            .map(|t| {
                texture(
                    &self.device,
                    &self.queue,
                    t.width,
                    t.height,
                    as_bytes(&t.pixels),
                )
            })
            .collect();
        let mut materials: Vec<wgpu::BindGroup> = scene
            .materials
            .iter()
            .map(|m| {
                let tex = m.texture.and_then(|t| textures.get(t as usize));
                let flags = [
                    if tex.is_some() { 1.0 } else { 0.0 },
                    if m.alpha_only { 1.0 } else { 0.0 },
                    m.alpha_cutoff.unwrap_or(-1.0),
                    0.0,
                ];
                self.material(m.color, flags, tex.unwrap_or(&self.white))
            })
            .collect();
        if materials.is_empty() {
            materials.push(self.material([0.8, 0.8, 0.8, 1.0], [0.0, 0.0, -1.0, 0.0], &self.white));
        }
        let draws = scene
            .draws
            .iter()
            .map(|d| {
                (
                    d.first,
                    d.count,
                    (d.material as usize).min(materials.len() - 1) as u32,
                )
            })
            .collect();
        let (lo, hi) = (scene.info.bbox_min, scene.info.bbox_max);
        let center = [
            (lo[0] + hi[0]) * 0.5,
            (lo[1] + hi[1]) * 0.5,
            (lo[2] + hi[2]) * 0.5,
        ];
        let d = [hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]];
        let radius = ((d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt() * 0.5).max(1e-4);
        Mesh {
            key,
            vb,
            ib,
            materials,
            draws,
            center,
            radius,
            half: [d[0] * 0.5, d[1] * 0.5, d[2] * 0.5],
        }
    }

    fn material(
        &self,
        color: [f32; 4],
        flags: [f32; 4],
        view: &wgpu::TextureView,
    ) -> wgpu::BindGroup {
        let mut data = [0f32; 8];
        data[..4].copy_from_slice(&color);
        data[4..].copy_from_slice(&flags);
        let buf = self
            .device
            .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: None,
                contents: as_bytes(&data),
                usage: wgpu::BufferUsages::UNIFORM,
            });
        self.device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: None,
            layout: &self.material_layout,
            entries: &[
                wgpu::BindGroupEntry {
                    binding: 0,
                    resource: buf.as_entire_binding(),
                },
                wgpu::BindGroupEntry {
                    binding: 1,
                    resource: wgpu::BindingResource::TextureView(view),
                },
                wgpu::BindGroupEntry {
                    binding: 2,
                    resource: wgpu::BindingResource::Sampler(&self.sampler),
                },
            ],
        })
    }

    fn target(&mut self, w: u32, h: u32) {
        if self.target.as_ref().is_some_and(|t| t.w == w && t.h == h) {
            return;
        }
        let tex = |format, samples, usage| {
            self.device.create_texture(&wgpu::TextureDescriptor {
                label: None,
                size: wgpu::Extent3d {
                    width: w,
                    height: h,
                    depth_or_array_layers: 1,
                },
                mip_level_count: 1,
                sample_count: samples,
                dimension: wgpu::TextureDimension::D2,
                format,
                usage,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
        };
        let msaa = tex(COLOR, SAMPLES, wgpu::TextureUsages::RENDER_ATTACHMENT)
            .create_view(&Default::default());
        let resolve = tex(
            COLOR,
            1,
            wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::COPY_SRC,
        );
        let depth = tex(DEPTH, SAMPLES, wgpu::TextureUsages::RENDER_ATTACHMENT)
            .create_view(&Default::default());
        let readback = self.device.create_buffer(&wgpu::BufferDescriptor {
            label: None,
            size: (padded_row(w) * h) as u64,
            usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
            mapped_at_creation: false,
        });
        self.target = Some(Target {
            w,
            h,
            msaa,
            resolve,
            depth,
            readback,
        });
    }

    fn render(&mut self, req: &Request) -> RenderImage {
        let (w, h) = (req.width.clamp(16, 2048), req.height.clamp(16, 2048));
        if self.mesh.as_ref().is_none_or(|m| m.key != req.key) {
            self.mesh = None;
            self.mesh = Some(self.upload(req.key, &req.scene));
        }
        self.target(w, h);
        let mesh = self.mesh.as_ref().expect("uploaded");
        let t = self.target.as_ref().expect("made");
        self.queue.write_buffer(
            &self.frame_uniforms,
            0,
            as_bytes(&frame_uniforms(mesh, req.camera, w as f32 / h as f32)),
        );

        let resolve_view = t.resolve.create_view(&Default::default());
        let mut enc = self.device.create_command_encoder(&Default::default());
        {
            let mut pass = enc.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: None,
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &t.msaa,
                    resolve_target: Some(&resolve_view),
                    depth_slice: None,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color::TRANSPARENT),
                        store: wgpu::StoreOp::Discard,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &t.depth,
                    depth_ops: Some(wgpu::Operations {
                        load: wgpu::LoadOp::Clear(1.0),
                        store: wgpu::StoreOp::Discard,
                    }),
                    stencil_ops: None,
                }),
                timestamp_writes: None,
                occlusion_query_set: None,
                multiview_mask: None,
            });
            pass.set_pipeline(&self.pipeline);
            pass.set_bind_group(0, &self.frame_group, &[]);
            pass.set_vertex_buffer(0, mesh.vb.slice(..));
            pass.set_index_buffer(mesh.ib.slice(..), wgpu::IndexFormat::Uint32);
            for &(first, count, material) in &mesh.draws {
                pass.set_bind_group(1, &mesh.materials[material as usize], &[]);
                pass.draw_indexed(first..first + count, 0, 0..1);
            }
        }
        let padded = padded_row(w);
        enc.copy_texture_to_buffer(
            t.resolve.as_image_copy(),
            wgpu::TexelCopyBufferInfo {
                buffer: &t.readback,
                layout: wgpu::TexelCopyBufferLayout {
                    offset: 0,
                    bytes_per_row: Some(padded),
                    rows_per_image: Some(h),
                },
            },
            wgpu::Extent3d {
                width: w,
                height: h,
                depth_or_array_layers: 1,
            },
        );
        self.queue.submit([enc.finish()]);
        let slice = t.readback.slice(..);
        slice.map_async(wgpu::MapMode::Read, |_| {});
        let _ = self.device.poll(wgpu::PollType::wait_indefinitely());
        let mut pixels = Vec::with_capacity((w * h * 4) as usize);
        {
            let data = slice.get_mapped_range().expect("mapped");
            for row in 0..h {
                let o = (row * padded) as usize;
                pixels.extend_from_slice(&data[o..o + (w * 4) as usize]);
            }
        }
        t.readback.unmap();
        // Already BGRA, which GPUI wants.
        let img = image::RgbaImage::from_raw(w, h, pixels).expect("sized");
        RenderImage::new(smallvec::smallvec![image::Frame::new(img)])
    }
}

const FRAME_BYTES: usize = 4 * (16 + 4 * 4);

/// View-projection, eye, and the thumbnail lights turned into world space.
fn frame_uniforms(mesh: &Mesh, cam: Camera, aspect: f32) -> [f32; 32] {
    let (right, up, back) = basis(cam);
    let fov = autoasset_render::FOV_DEG.to_radians();
    let dist = fit(mesh, aspect) / cam.zoom;
    let c = mesh.center;
    let eye = [
        c[0] + back[0] * dist,
        c[1] + back[1] * dist,
        c[2] + back[2] * dist,
    ];
    let near = (dist - mesh.radius * 1.5).max(mesh.radius * 0.01);
    let far = dist + mesh.radius * 1.5;
    let view = [
        right[0],
        up[0],
        back[0],
        0.0, //
        right[1],
        up[1],
        back[1],
        0.0, //
        right[2],
        up[2],
        back[2],
        0.0, //
        -dot(right, eye),
        -dot(up, eye),
        -dot(back, eye),
        1.0,
    ];
    let f = 1.0 / (fov * 0.5).tan();
    let proj = [
        f / aspect,
        0.0,
        0.0,
        0.0, //
        0.0,
        f,
        0.0,
        0.0, //
        0.0,
        0.0,
        far / (near - far),
        -1.0, //
        0.0,
        0.0,
        near * far / (near - far),
        0.0,
    ];
    let vp = mul(&proj, &view);
    let to_world = |v: [f32; 3]| {
        let v = normalize(v);
        normalize([
            right[0] * v[0] + up[0] * v[1] + back[0] * v[2],
            right[1] * v[0] + up[1] * v[1] + back[1] * v[2],
            right[2] * v[0] + up[2] * v[1] + back[2] * v[2],
        ])
    };
    let key = to_world([-0.45, 0.7, 0.55]);
    let fill = to_world([0.7, 0.1, 0.3]);
    let mut out = [0f32; 32];
    out[..16].copy_from_slice(&vp);
    out[16..19].copy_from_slice(&eye);
    out[20..23].copy_from_slice(&key);
    out[24..27].copy_from_slice(&fill);
    out[28..31].copy_from_slice(&[0.0, 1.0, 0.0]);
    out
}

/// The camera's right, up and back (towards the viewer) directions.
fn basis(cam: Camera) -> ([f32; 3], [f32; 3], [f32; 3]) {
    let (yaw, pitch) = (cam.yaw.to_radians(), cam.pitch.to_radians());
    let back = [
        pitch.cos() * yaw.sin(),
        pitch.sin(),
        pitch.cos() * yaw.cos(),
    ];
    let right = normalize(cross([0.0, 1.0, 0.0], back));
    (right, cross(back, right), back)
}

/// The camera distance that frames the bounding box from the thumbnail's angle. The box is looser
/// than the model, so a small margin is enough. Orbiting keeps it, so the model doesn't grow and shrink as it turns.
fn fit(mesh: &Mesh, aspect: f32) -> f32 {
    let (right, up, back) = basis(Camera::default());
    let tan_y = (autoasset_render::FOV_DEG.to_radians() * 0.5).tan();
    let tan_x = tan_y * aspect;
    let h = mesh.half;
    let mut dist = mesh.radius * 0.01;
    for i in 0..8 {
        let s = |bit: u32| if i & bit == 0 { -1.0 } else { 1.0 };
        let d = [h[0] * s(1), h[1] * s(2), h[2] * s(4)];
        let (x, y, z) = (dot(d, right), dot(d, up), dot(d, back));
        dist = dist.max(z + (x.abs() / tan_x).max(y.abs() / tan_y) / 0.98);
    }
    // Never inside the model.
    dist.max(mesh.radius * 1.05)
}

/// Column-major 4×4 product.
fn mul(a: &[f32; 16], b: &[f32; 16]) -> [f32; 16] {
    let mut o = [0f32; 16];
    for c in 0..4 {
        for r in 0..4 {
            o[c * 4 + r] = (0..4).map(|k| a[k * 4 + r] * b[c * 4 + k]).sum();
        }
    }
    o
}

fn dot(a: [f32; 3], b: [f32; 3]) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

fn cross(a: [f32; 3], b: [f32; 3]) -> [f32; 3] {
    [
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    ]
}

fn normalize(v: [f32; 3]) -> [f32; 3] {
    let l = dot(v, v).sqrt().max(1e-12);
    [v[0] / l, v[1] / l, v[2] / l]
}

fn padded_row(w: u32) -> u32 {
    (w * 4).div_ceil(256) * 256
}

fn texture(
    device: &wgpu::Device,
    queue: &wgpu::Queue,
    w: u32,
    h: u32,
    rgba: &[u8],
) -> wgpu::TextureView {
    device
        .create_texture_with_data(
            queue,
            &wgpu::TextureDescriptor {
                label: None,
                size: wgpu::Extent3d {
                    width: w,
                    height: h,
                    depth_or_array_layers: 1,
                },
                mip_level_count: 1,
                sample_count: 1,
                dimension: wgpu::TextureDimension::D2,
                format: wgpu::TextureFormat::Rgba8Unorm,
                usage: wgpu::TextureUsages::TEXTURE_BINDING,
                view_formats: &[],
                texture_binding_view_dimension: None,
            },
            wgpu::util::TextureDataOrder::LayerMajor,
            rgba,
        )
        .create_view(&Default::default())
}

/// Plain-old-data slices as bytes, for buffer uploads.
fn as_bytes<T: Copy>(v: &[T]) -> &[u8] {
    // SAFETY: only used on `#[repr(C)]` structs of f32/u8 and on primitive arrays, which have no
    // padding bytes left uninitialised and no invalid bit patterns as bytes.
    unsafe { std::slice::from_raw_parts(v.as_ptr() as *const u8, std::mem::size_of_val(v)) }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn identity_product() {
        let id = [
            1., 0., 0., 0., 0., 1., 0., 0., 0., 0., 1., 0., 0., 0., 0., 1.,
        ];
        let m: [f32; 16] = std::array::from_fn(|i| i as f32);
        assert_eq!(mul(&id, &m), m);
        assert_eq!(mul(&m, &id), m);
    }

    #[test]
    fn camera_clamps() {
        let mut c = Camera::default();
        c.orbit(0.0, 1000.0);
        assert_eq!(c.pitch, 89.0);
        c.zoom_by(100.0);
        assert_eq!(c.zoom, 8.0);
    }
}

/// Renders models offscreen to PNGs, to check the preview without opening a window:
/// `AUTOASSET_HOME=… PREVIEW_ASSETS=id,id PREVIEW_OUT=dir cargo test -p autoasset-app -- --ignored preview_png`
#[cfg(test)]
mod offscreen {
    use super::*;
    use crate::library::{Library, LocalLibrary};

    #[test]
    #[ignore = "needs a catalog and a GPU"]
    fn preview_png() {
        let lib = LocalLibrary::open(autoasset_core::db::default_home()).expect("catalog");
        let out = std::path::PathBuf::from(std::env::var("PREVIEW_OUT").expect("PREVIEW_OUT"));
        let mut gpu = Gpu::new().expect("GPU adapter");
        for (i, id) in std::env::var("PREVIEW_ASSETS")
            .expect("PREVIEW_ASSETS")
            .split(',')
            .enumerate()
        {
            let scene = Arc::new(lib.model_scene(id).expect("model"));
            for (j, camera) in [
                Camera::default(),
                Camera {
                    yaw: 200.0,
                    pitch: 10.0,
                    zoom: 1.6,
                },
            ]
            .into_iter()
            .enumerate()
            {
                let t0 = std::time::Instant::now();
                let req = Request {
                    key: i as u64,
                    scene: scene.clone(),
                    camera,
                    width: 612,
                    height: 496,
                    token: 0,
                };
                let img = gpu.render(&req);
                eprintln!(
                    "{id} view {j}: {:.2} ms",
                    t0.elapsed().as_secs_f64() * 1000.0
                );
                let frame = &img.as_bytes(0).expect("frame");
                let mut rgba = frame.to_vec();
                for p in rgba.as_chunks_mut::<4>().0 {
                    p.swap(0, 2);
                }
                image::RgbaImage::from_raw(612, 496, rgba)
                    .expect("sized")
                    .save(out.join(format!("{id}-{j}.png")))
                    .expect("png");
            }
        }
    }
}
