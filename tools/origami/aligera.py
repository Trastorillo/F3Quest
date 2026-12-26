# Aligera los escaneos de origami: 6.000 triángulos y una textura de 512 con el color del papel. Los originales no van en el repo.
# blender -b --factory-startup -P aligera.py -- salida entrada.glb...
import bpy, sys, os, math, mathutils, numpy as np
a=sys.argv[sys.argv.index('--')+1:]; out=a[0]; TRIS=6000; TEX=512
for path in a[1:]:
    name=os.path.basename(path)[:-4].rstrip('.')
    if os.path.exists(f'{out}/low/{name}.npz'): continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    ms=[o for o in bpy.data.objects if o.type=='MESH']
    for o in bpy.data.objects: o.select_set(o in ms)
    bpy.context.view_layer.objects.active=ms[0]
    if len(ms)>1: bpy.ops.object.join()
    hi=bpy.context.view_layer.objects.active
    M=hi.matrix_world.copy(); hi.parent=None; hi.matrix_world=mathutils.Matrix(); hi.data.transform(M)
    n=len(hi.data.vertices); co=np.empty(n*3,'f'); hi.data.vertices.foreach_get('co',co); co=co.reshape(-1,3)
    lo_,up=co.min(0),co.max(0); k=1/max(up-lo_); c=(lo_+up)/2
    hi.data.transform(mathutils.Matrix.Scale(k,4)@mathutils.Matrix.Translation((-c[0],-c[1],-lo_[2])))
    # el color, como luz propia: así se pasa tal cual
    im=next((i for i in bpy.data.images if i.size[0]),None)
    m=bpy.data.materials.new('hi'); m.use_nodes=True; t=m.node_tree; t.nodes.clear()
    e=t.nodes.new('ShaderNodeEmission'); o_=t.nodes.new('ShaderNodeOutputMaterial'); t.links.new(e.outputs[0],o_.inputs[0])
    if im: s=t.nodes.new('ShaderNodeTexImage'); s.image=im
    else: s=t.nodes.new('ShaderNodeVertexColor'); s.layer_name=hi.data.color_attributes[0].name
    t.links.new(s.outputs[0],e.inputs[0]); hi.data.materials.clear(); hi.data.materials.append(m)
    for p in hi.data.polygons[:1]: pass
    hi.data.polygons.foreach_set('material_index',np.zeros(len(hi.data.polygons),'i'))
    lo=hi.copy(); lo.data=hi.data.copy(); bpy.context.collection.objects.link(lo)
    for o in bpy.data.objects: o.select_set(o==lo)
    bpy.context.view_layer.objects.active=lo
    def mod(kind,**kw):
        x=lo.modifiers.new('x',kind)
        for q,v in kw.items(): setattr(x,q,v)
        bpy.ops.object.modifier_apply(modifier=x.name)
    mod('WELD',merge_threshold=2e-4)
    while len(lo.data.uv_layers): lo.data.uv_layers.remove(lo.data.uv_layers[0])
    # fuera los trocitos sueltos del escaneo
    import bmesh; bm=bmesh.new(); bm.from_mesh(lo.data); left=set(bm.verts); parts=[]
    while left:
        stack=[left.pop()]; part=list(stack)
        while stack:
            for ed in stack.pop().link_edges:
                for w_ in ed.verts:
                    if w_ in left: left.discard(w_); stack.append(w_); part.append(w_)
        parts.append(part)
    big=max(map(len,parts)); drop=[v for q in parts if len(q)<big*0.05 for v in q]
    bmesh.ops.delete(bm,geom=drop,context='VERTS'); bm.to_mesh(lo.data); bm.free()
    f=len(lo.data.polygons)
    if f>200000: mod('DECIMATE',ratio=200000/f); f=len(lo.data.polygons)
    mod('DECIMATE',ratio=min(1,TRIS/f)); mod('TRIANGULATE')
    bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(66),island_margin=0.004); bpy.ops.object.mode_set(mode='OBJECT')
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(35))
    b=bpy.data.images.new('b',TEX,TEX); m2=bpy.data.materials.new('lo'); m2.use_nodes=True; t=m2.node_tree; t.nodes.clear()
    s=t.nodes.new('ShaderNodeTexImage'); s.image=b; e=t.nodes.new('ShaderNodeEmission'); o_=t.nodes.new('ShaderNodeOutputMaterial')
    t.links.new(e.outputs[0],o_.inputs[0]); t.nodes.active=s; lo.data.materials.clear(); lo.data.materials.append(m2)
    sc=bpy.context.scene; sc.render.engine='CYCLES'; sc.cycles.samples=4; sc.cycles.device='CPU'; sc.render.threads_mode='FIXED'; sc.render.threads=5
    hi.select_set(True); lo.select_set(True); bpy.context.view_layer.objects.active=lo
    bpy.ops.object.bake(type='EMIT',use_selected_to_active=True,cage_extrusion=0.012,max_ray_distance=0.03,margin=6)
    b.filepath_raw=f'{out}/low/{name}.png'; b.file_format='PNG'; b.save()
    d=lo.data; L=len(d.loops); vi=np.empty(L,'i'); d.loops.foreach_get('vertex_index',vi)
    P=np.empty(len(d.vertices)*3,'f'); d.vertices.foreach_get('co',P); P=P.reshape(-1,3)[vi]
    N=np.empty(L*3,'f'); d.corner_normals.foreach_get('vector',N); N=N.reshape(-1,3)
    U=np.empty(L*2,'f'); d.uv_layers[0].data.foreach_get('uv',U); U=U.reshape(-1,2)
    np.savez(f'{out}/low/{name}.npz',p=P,n=N,u=U)
    # vista: cuatro lados
    t.links.new(s.outputs[0],e.inputs[0]); hi.hide_render=True; sc.cycles.samples=16; sc.render.resolution_x=sc.render.resolution_y=256
    w=bpy.data.worlds.new('w'); sc.world=w; w.use_nodes=True; w.node_tree.nodes['Background'].inputs[0].default_value=(.18,.2,.24,1)
    sc.view_settings.view_transform='Standard'; cd=bpy.data.cameras.new('c'); cam=bpy.data.objects.new('c',cd); bpy.context.collection.objects.link(cam); sc.camera=cam
    cd.type='ORTHO'; cd.ortho_scale=1.35; h=(up[2]-lo_[2])*k/2
    for i,g in enumerate((0,90,180,270)):
        r=math.radians(g); at=mathutils.Vector((0,0,h)); pos=at+mathutils.Vector((math.sin(r)*3,-math.cos(r)*3,1.1)); cam.location=pos
        cam.rotation_euler=(at-pos).to_track_quat('-Z','Y').to_euler(); sc.render.filepath=f'{out}/ver/{name}_{i}.png'; bpy.ops.render.render(write_still=True)
    print('LISTA',name,len(d.polygons),'tri; medidas',[round(float(x),2) for x in (up-lo_)*k],flush=True)
