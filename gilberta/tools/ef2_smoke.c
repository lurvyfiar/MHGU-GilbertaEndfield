/* Build from gilberta/ after build_gilberta.ps1. Place the exe next to a GPK.
 * zig cc -O2 -Iinclude -Ibackend tools/ef2_smoke.c ../build/gilberta_frontend.o
 *   ../build/gilberta_ef2_shaders.o -I../valor_ls_vfx/include ../build/valor_ls_state.o
 *   ../build/valor_ls_shaders.o ../build/valor_ls_vfx.o -luser32 -o ../build/ef2_smoke.exe
 * Set EF2_VALIDATE=1 with VK_LAYER_KHRONOS_validation available to also
 * check core Vulkan usage and synchronization. */
#undef NDEBUG
#include <assert.h>
#include "gilberta_backend.c"
#define LOAD(f) PFN_##f f=(void *)GetProcAddress(vk,#f); assert(f)
#define SET(prefix,f) prefix##f=(void *)GetProcAddress(vk,#f); assert(prefix##f)
#define OK(x) do {VkResult status=(x); if (status) {fprintf(stderr,#x " failed %d\n",status);return 1;}} while(0)
static uint64_t pending(void) {return 1;}

static uint64_t test_frame;
static uint64_t frame_counter(void) {return test_frame;}
static unsigned validation_errors;
static VkBool32 VKAPI_CALL report_validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT type,const VkDebugUtilsMessengerCallbackDataEXT *data,void *user) {
    (void)type; (void)user;
    fprintf(stderr,"%s\n",data->pMessage);
    if (severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++validation_errors;
    return VK_FALSE;
}

/* Force the 30 Hz clamp and therefore eight fixed steps per frame. */
static void next_frame(const GilbertaGpuBoneUbo *rig,unsigned slot,CmdBindState *actor) {
    ++test_frame;
    QueryPerformanceCounter(&ef.last_tick);
    ef.last_tick.QuadPart-=g_qpc_freq.QuadPart;
    assert(ef_fk(rig,slot,actor,NULL));
}

static void check_reset(void) {
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        EfParticle *p=&ef.dynamics.particles[i];
        assert(!memcmp(&p->pos,&p->target,sizeof p->pos));
        assert(!ef_dot(p->velocity,p->velocity));
    }
}

static void check_physics(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    EfDynamics *d=&ef.dynamics;
    assert(ef.h.chain_node_count==147 && ef.h.collider_count==11);
    assert(ef_joint(GILB_BONE_HEAD)[13]>ef_joint(GILB_BONE_PELVIS)[13]);
    unsigned roots=0,exempt=0,contacts=0;
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        roots+=d->nodes[i].parent_node<0;
        for (unsigned j=0;j<ef.h.collider_count;j++) exempt+=!d->particles[i].contact_radius[j];
    }
    assert(roots==39 && exempt);
    g_params.physics_enabled=true;
    next_frame(&rig,3,actor);
    check_reset();
    float max_err=0,penetration=0,max_motion=0,ms=0,worst=0;
    for (int frame=0;frame<60;frame++) {
        for (unsigned i=0;i<GILB_BONE_COUNT_USED;i++) rig.bones[i][12]=4*sinf(frame*.16f);
        next_frame(&rig,3,actor);
        assert(g_telemetry.active_chain_nodes==147 && isfinite(g_telemetry.physics_step_ms));
        ms+=g_telemetry.physics_step_ms;
        worst=fmaxf(worst,g_telemetry.physics_step_ms);
        float time=d->time;
        assert(ef_fk(&rig,4,actor,NULL) && time==d->time);
        assert(!memcmp(ef.palette.map+3*EF_PALETTE_SIZE,ef.palette.map+4*EF_PALETTE_SIZE,ef.h.skin_bone_count*64));
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            GpkChainNode *n=d->nodes+i;
            assert(isfinite(ef_dot(p->pos,p->pos)) && isfinite(ef_dot(p->velocity,p->velocity)));
            EfVec error=ef_sub(p->pos,ef_vec(ef.world[n->bone_index]+12));
            assert(ef_dot(error,error)<.00001f);
            if (n->parent_node<0) {assert(!memcmp(&p->pos,&p->target,sizeof p->pos));continue;}
            EfVec seg=ef_sub(p->pos,d->particles[n->parent_node].pos);
            max_err=fmaxf(max_err,fabsf(sqrtf(ef_dot(seg,seg))-p->length*d->scale));
            if (!p->coat && !p->contact_chain)
                assert(ef_dot(ef_unit(seg,p->axis),p->axis)>=p->cone_cos-.0001f);
            EfVec motion=ef_sub(p->pos,p->target);
            max_motion=fmaxf(max_motion,sqrtf(ef_dot(motion,motion)));
            for (unsigned j=0;j<ef.h.collider_count;j++) {
                if (!p->contact_radius[j]) continue;
                EfCapsule *c=d->capsules+j;
                EfVec v=ef_capsule_delta(c,p->pos);
                float depth=p->contact_radius[j]*d->scale-sqrtf(ef_dot(v,v));
                if (depth>-.005f) contacts++;
                penetration=fmaxf(penetration,depth);
            }
        }
    }
    printf("XPBD 60 frames: %u roots, %u exempt pairs, %u contacts, max motion %.4f cm, length err %.7f cm, penetration %.7f cm, mean %.4f ms, max %.4f ms\n",
        roots,exempt,contacts,max_motion,max_err,penetration,ms/60,worst);
    assert(fabsf(d->time-2)<.0001f && contacts && max_motion>.1f && max_err<.001f && penetration<.001f);
    for (unsigned i=0;i<GILB_BONE_COUNT_USED;i++) rig.bones[i][12]+=200;
    next_frame(&rig,3,actor);
    check_reset();
    g_params.physics_enabled=false;
    next_frame(&rig,3,actor);
    assert(!g_telemetry.active_chain_nodes && !g_telemetry.physics_step_ms);
    g_params.physics_enabled=true;
    next_frame(&rig,3,actor);
    check_reset();
    g_params.character_scale=1.25f;
    next_frame(&rig,3,actor);
    check_reset();
    float time=d->time;
    for (unsigned i=0;i<ef.h.bone_count;i++) ef.world[i][12]+=.25f;
    ef_simulate(1.f/300,1.25f);
    assert(d->time==time);
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        int parent=d->nodes[i].parent_node;
        if (parent<0) continue;
        EfVec seg=ef_sub(d->particles[i].pos,d->particles[parent].pos);
        assert(fabsf(sqrtf(ef_dot(seg,seg))-d->particles[i].length*1.25f)<.001f);
    }
    ef_simulate(1.f/300,1.25f);
    assert(fabsf(d->time-time-EF_STEP)<1e-6f);
    g_params.character_scale=1;
    g_params.physics_enabled=false;
    puts("PASS 240Hz, duplicate pass, FK writeback, 200 cm teleport, toggle, 1.25x scaling and 300 FPS");
}

static void check_controls(void) {
    EfDynamics *d=&ef.dynamics;
    GilbertaFrontendParams saved=g_params;
    assert(d->particles[31].region==EF_COAT_RIGHT && d->particles[56].region==EF_COAT_BACK);
    assert(d->particles[80].region==EF_HAIR && d->particles[94].region==EF_HAIR);
    assert(d->particles[97].region==EF_SLEEVE);
    static const int pairs[][2]={{38,68},{62,44},{44,50},{50,56},{56,74},{74,68}};
    unsigned panels[ARRAY_LEN(pairs)]={0};
    for (unsigned i=0;i<d->seam_count;i++) {
        EfSeam *s=d->seams+i;
        EfParticle *a=d->particles+s->a,*b=d->particles+s->b;
        assert(a->coat && b->coat && a->depth==b->depth && a->depth>=1 && a->depth<=5);
        unsigned k=0;
        while (k<ARRAY_LEN(pairs) && (a->root!=pairs[k][0] || b->root!=pairs[k][1])) k++;
        assert(k<ARRAY_LEN(pairs));
        /* Both front-to-side seams gather toward -Z. The continuous
         * L_c -> L_d -> M_d -> R_d -> R_c wrap runs along +X. */
        EfVec bind=ef_sub(ef_vec(ef.rest[d->nodes[s->b].bone_index]+12),
                          ef_vec(ef.rest[d->nodes[s->a].bone_index]+12));
        assert(s->order==(k==1?-1.f:1.f));
        assert(k<2?bind.z<0:bind.x>0);
        panels[k]|=1u<<(a->depth-1);
    }
    for (unsigned k=0;k<ARRAY_LEN(pairs);k++) assert(panels[k]==31);
    EfVec down={0,-1,0},up={0,1,0};
    EfFrame flip=ef_swing_frame(up,down,(EfVec){1,0,0});
    assert(fabsf(ef_dot(ef_rotate(&flip,up),down)-.995f)<1e-5f);
    assert(ef_dot(flip.x,ef_cross(flip.y,flip.z))>.99999f);

    memcpy(ef.world,ef.rest,sizeof ef.world);
    d->initialized=false;
    ef_simulate(EF_STEP,1);
    float time=d->time;
    ef_simulate(.5f,1);
    assert(fabsf(d->time-time-8*EF_STEP)<.00001f && d->remainder<EF_STEP);
    g_params.physics_coat_enabled=g_params.physics_hair_enabled=g_params.physics_sleeves_enabled=false;
    ef_simulate(EF_STEP,1);
    ef_pose_chains();
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        EfParticle *p=d->particles+i;
        if (p->region==EF_OTHER) continue;
        unsigned bone=d->nodes[i].bone_index;
        assert(!memcmp(ef.world[bone],ef.rest[bone],sizeof ef.world[bone]));
        assert(!ef_dot(p->velocity,p->velocity));
    }
    g_params=saved;
    g_params.physics_lateral_seams_enabled=false;
    /* Test the angular constraint in isolation. Contacts take priority. */
    g_params.physics_colliders_enabled=false;
    g_params.physics_max_coat_angle_deg=12;
    g_params.physics_inertia_scale=1.5f;
    memcpy(ef.world,ef.rest,sizeof ef.world);
    ef_simulate(EF_STEP,1);
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        EfParticle *p=d->particles+i;
        if (!p->coat || !p->depth) continue;
        EfVec dir=ef_unit(ef_sub(p->pos,d->particles[d->nodes[i].parent_node].pos),p->axis);
        if (p->inner>=0) continue;
        float cap=12;
        assert(-dir.y>=cosf(cap*EF_DEG)-.00001f);
        assert(ef_dot(p->velocity,p->velocity)<100*100);
    }
    /* Exercise the 65 degree setting and maximum inertia during an extreme FK pitch. */
    g_params.physics_max_coat_angle_deg=65;
    g_params.physics_lateral_seams_enabled=true;
    float peak=0;
    for (int frame=0;frame<90;frame++) {
        float a=frame*.03f;
        float pose[16]={1,0,0,0, 0,cosf(a),sinf(a),0, 0,-sinf(a),cosf(a),0, 0,0,frame*20.f,1};
        for (unsigned i=0;i<ef.h.bone_count;i++) ef_mul(ef.world[i],pose,ef.rest[i]);
        ef_simulate(1.f/60,1);
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            if (!p->coat || !p->depth) continue;
            EfVec dir=ef_sub(p->relative,d->particles[d->nodes[i].parent_node].relative);
            float angle=acosf(fminf(1,ef_dot(ef_unit(dir,p->axis),d->coat_down)))/EF_DEG;
            if (p->inner>=0) continue;
            assert(angle<=65.001f);
            peak=fmaxf(peak,angle);
        }
    }
    printf("extreme pitch at 65 deg Studio limit: peak %.4f deg\n",peak);
    g_params=saved;
    d->initialized=false;
    puts("PASS 6 seam pairs x 5 depths, unsewn strap, antiparallel swing, dt clamp, FK toggles and 12 deg cap");
}

static void check_contact(void) {
    EfDynamics *d=&ef.dynamics;
    unsigned thigh=0;
    while (thigh<ef.h.collider_count && d->colliders[thigh].bone_index!=ef.canonical[GILB_BONE_THIGH_L])
        thigh++;
    assert(thigh<ef.h.collider_count);
    EfCapsule bind[32];
    ef_capsules(bind,ef.rest,1);
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        EfParticle *p=d->particles+i;
        for (unsigned j=0;j<ef.h.collider_count;j++) {
            unsigned bone=d->colliders[j].bone_index;
            if (p->coat) {
                if (!ef_body_collider(bone)) assert(!p->contact_radius[j]);
                if (ef_lower_body(bone)) {
                    float r=bind[j].radius+d->margin;
                    assert(r>0 && fabsf(p->contact_radius[j]-r)<.0001f);
                }
            } else if (p->region==EF_HAIR || p->region==EF_SLEEVE) {
                bool allowed=bone==ef.canonical[GILB_BONE_HEAD] || bone==ef.canonical[GILB_BONE_PELVIS] ||
                             bone==ef.canonical[GILB_BONE_SPINE2_CHEST] || (p->region==EF_HAIR &&
                             (bone==ef.canonical[GILB_BONE_UPPERARM_L] || bone==ef.canonical[GILB_BONE_UPPERARM_R]));
                EfVec v=ef_capsule_delta(bind+j,ef_vec(ef.rest[d->nodes[i].bone_index]+12));
                float pad=d->nodes[i].radius;
                float expected=allowed && sqrtf(ef_dot(v,v))>=d->colliders[j].radius+pad?bind[j].radius+pad:0;
                assert(fabsf(p->contact_radius[j]-expected)<.0001f);
            }
        }
    }
    memcpy(ef.world,ef.rest,sizeof ef.world);
    d->initialized=false;
    ef_simulate(EF_STEP,1);
    /* Sweep the real left thigh capsule into the front rail in one tick.
     * Lower its top so the anchored yoke is clear throughout the stroke. */
    EfParticle *p=d->particles+40;
    EfVec before=p->pos;
    float *m=ef_joint(GILB_BONE_THIGH_L);
    m[12]+=9;
    m[13]-=10;
    m[14]+=8;
    float penetration=0,outward=0,push=0,tip_speed=0;
    unsigned hits=0;
    for (int tick=0;tick<32;tick++) {
        if (tick>0 && tick<9) m[12]+=.08f;
        ef_simulate(EF_STEP,1);
        EfVec delta=ef_capsule_delta(d->capsules+thigh,p->pos);
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *q=d->particles+i;
            if (!q->coat || !q->depth) continue;
            EfVec gap=ef_capsule_delta(d->capsules+thigh,q->pos);
            penetration=fmaxf(penetration,q->contact_radius[thigh]-sqrtf(ef_dot(gap,gap)));
            EfVec seg=ef_sub(q->pos,d->particles[d->nodes[i].parent_node].pos);
            assert(fabsf(sqrtf(ef_dot(seg,seg))-q->length)<.001f);
            if (i>40 && i<=43) tip_speed=fmaxf(tip_speed,sqrtf(ef_dot(q->velocity,q->velocity)));
        }
        if (!tick) push=ef_dot(ef_sub(p->pos,before),ef_unit(delta,p->axis));
        if (p->contacts&(1u<<thigh)) {
            hits++;
            outward=fmaxf(outward,ef_dot(p->velocity,ef_unit(delta,p->axis)));
        }
    }
    printf("thigh sweep %u contacts, first push %.4f cm, max penetration %.7f cm, outward %.7f cm/s, downstream peak %.3f cm/s\n",
           hits,push,penetration,outward,tip_speed);
    assert(hits==32 && push>2 && penetration<.001f && outward<.001f && tip_speed<100);
    g_params.physics_colliders_enabled=false;
    d->initialized=false;
    ef_simulate(EF_STEP,1);
    ef_simulate(EF_STEP,1);
    EfVec delta=ef_capsule_delta(d->capsules+thigh,p->pos);
    assert(!p->contacts && sqrtf(ef_dot(delta,delta))<p->contact_radius[thigh]-2);
    g_params.physics_colliders_enabled=true;
    d->initialized=false;
}

static unsigned debug_lines,debug_dots,debug_roots,debug_red;
static void *debug_list(void) {return &debug_lines;}
static void debug_line(void *list,GilbertaImVec2 a,GilbertaImVec2 b,uint32_t color,float thickness) {
    assert(list==&debug_lines && isfinite(a.x+a.y+b.x+b.y) && thickness>0);
    debug_lines++;
    debug_red+=color==0xff3030ff;
}
static void debug_dot(void *list,GilbertaImVec2 a,float radius,uint32_t color,int segments) {
    assert(list==&debug_lines && isfinite(a.x+a.y) && radius>0 && color && segments>0);
    debug_dots++;
}
static void debug_root(void *list,GilbertaImVec2 a,float radius,uint32_t color,int segments,float thickness) {
    assert(thickness>0);
    debug_dot(list,a,radius,color,segments);
    debug_roots++;
}

static void check_debug(void) {
    GilbertaImGuiApi saved=g_ig;
    g_ig=(GilbertaImGuiApi){.igGetBackgroundDrawList_Nil=debug_list,.ImDrawList_AddLine=debug_line,
        .ImDrawList_AddCircle=debug_root,.ImDrawList_AddCircleFilled=debug_dot};
    g_params.enabled=g_params.physics_enabled=true;
    g_params.physics_debug_draw_colliders=g_params.physics_debug_draw_chains=true;
    float vp[16]={.005f,0,0,0, 0,.005f,0,0, 0,0,.005f,0, 0,0,.5f,1};
    ef_capture(vp,(VkViewport){10,620,800,-600,0,1});
    GilbertaImVec2 point;
    assert(ef_screen(&ef_debug,(EfVec){100,100,0},&point) && point.x==610 && point.y==170);
    ef_debug_draw();
    assert(debug_lines==11*36+108 && debug_roots==39 && debug_dots==147 && debug_red);
    ef_debug.vp[15]=-1;
    assert(!ef_screen(&ef_debug,(EfVec){0},&point));
    assert(fabsf(g_telemetry.character_height_cm-189.27f)<.01f);
    assert(fabsf(g_telemetry.effective_gravity_cm_s2-1127)<.01f);
    const float *centers[]={g_telemetry.hip_capsule_center,g_telemetry.thigh_l_capsule_center,
                            g_telemetry.thigh_r_capsule_center};
    const float radii[]={g_telemetry.hip_capsule_radius,g_telemetry.thigh_l_capsule_radius,
                         g_telemetry.thigh_r_capsule_radius};
    const int ids[]={0,4,8};
    for (int j=0;j<3;j++) {
        EfCapsule *c=ef.dynamics.capsules+ids[j];
        EfVec diff=ef_sub(ef_vec(centers[j]),ef_add(c->start,ef_scale(c->segment,.5f)));
        assert(ef_dot(diff,diff)<1e-8f && fabsf(radii[j]-ef.dynamics.colliders[ids[j]].radius*1.05f)<.0001f);
    }
    printf("debug lines=%u dots=%u red=%u height=%.3f gravity=%.1f radii=%.3f/%.3f/%.3f\n",
           debug_lines,debug_dots,debug_red,g_telemetry.character_height_cm,g_telemetry.effective_gravity_cm_s2,
           radii[0],radii[1],radii[2]);
    g_ig=saved;
}

static void check_drape_sweep(void) {
    EfDynamics *d=&ef.dynamics;
    GilbertaFrontendParams saved=g_params;
    g_params.physics_wind_strength=0;
    d->initialized=false;
    memcpy(ef.world,ef.rest,sizeof ef.world);
    assert(d->outer[0]==144 && d->outer[1]==31);
    assert(fabsf(d->margin-2.46054f)<.001f);
    for (int k=0;k<2;k++) {
        g_params.physics_collider_radius_scale=k?2.f:0.f;
        ef_simulate(EF_STEP,1);
        float r=d->colliders[4].radius*(k?1.8f:.5f);
        assert(fabsf(d->capsules[4].radius-r)<.0001f);
        assert(fabsf(d->particles[40].contact_radius[4]-r-d->margin)<.0001f);
        /* A large slider value puts the first free joint inside the
         * padded hip in bind pose. Check the cap survives another tick. */
        assert(d->colliders[0].bone_index==ef.canonical[GILB_BONE_PELVIS]);
        EfVec v=ef_capsule_delta(d->capsules,ef_vec(ef.rest[d->nodes[57].bone_index]+12));
        float full=d->capsules[0].radius+d->margin,cap=sqrtf(ef_dot(v,v))-.1f;
        assert((full>cap)==(k!=0));
        ef_simulate(EF_STEP,1);
        assert(fabsf(d->particles[57].contact_radius[0]-fminf(cap,full))<.0001f);
        assert(fabsf(d->particles[58].contact_radius[0]-full)<.0001f);
        assert(fabsf(d->particles[58].hip_support-d->particles[57].hip_support-fmaxf(0,full-cap))<.0001f);
        assert(d->colliders[2].bone_index==ef.canonical[GILB_BONE_SPINE2_CHEST]);
        v=ef_capsule_delta(d->capsules+2,ef_vec(ef.rest[d->nodes[145].bone_index]+12));
        full=d->capsules[2].radius+d->margin;
        cap=sqrtf(ef_dot(v,v))-.1f;
        assert((full>cap)==(k!=0));
        assert(fabsf(d->particles[145].contact_radius[2]-fminf(cap,full))<.0001f);
    }
    g_params.physics_collider_radius_scale=saved.physics_collider_radius_scale;
    d->initialized=false;
    unsigned thigh_hits=0,shin_hits=0;
    float penetration=0,outward=0,gap[]={100,100},max_err=0,deflection=0;
    EfVec idle[EF_MAX_BONES];
    /* Two seconds of settling then four alternating 70 degree forward/back
     * kicks. Rotate both the thigh and shin around the live thigh pivot. */
    for (int f=0;f<=960;f++) {
        float angle=f<=480?0:70*EF_DEG*sinf((f-480)*360*EF_DEG/120);
        for (int side=0;side<2;side++) {
            int thigh=ef.canonical[side?GILB_BONE_THIGH_R:GILB_BONE_THIGH_L];
            int calf=ef.canonical[side?GILB_BONE_CALF_R:GILB_BONE_CALF_L];
            float *p=ef.rest[thigh]+12,c=cosf(angle),s=sinf(angle)*(side?-1:1);
            float pose[16]={1,0,0,0, 0,c,s,0, 0,-s,c,0, 0,p[1]*(1-c)+p[2]*s,p[2]*(1-c)-p[1]*s,1};
            ef_mul(ef.world[thigh],pose,ef.rest[thigh]);
            ef_mul(ef.world[calf],pose,ef.rest[calf]);
        }
        ef_simulate(EF_STEP,1);
        if (f==480) {
            EfVec bind=ef_sub(d->particles[61].fk,d->particles[56].fk);
            EfVec solved=ef_sub(d->particles[61].pos,d->particles[56].pos);
            float lean=atan2f(hypotf(solved.x,solved.z),-solved.y)/EF_DEG;
            printf("rear idle: bind %.3f deg, solved %.3f deg, rear offset %.3f -> %.3f cm\n",
                   atan2f(-bind.z,-bind.y)/EF_DEG,lean,-bind.z,-solved.z);
            assert(lean<10 && solved.y<bind.y-10);
            EfVec hem=ef_sub(d->particles[79].relative,d->particles[55].relative);
            EfVec rest=ef_sub(d->particles[79].fk,d->particles[55].fk);
            printf("idle hem %.3f cm (bind %.3f cm)\n",sqrtf(ef_dot(hem,hem)),sqrtf(ef_dot(rest,rest)));
            assert(ef_dot(hem,hem)<.36f*ef_dot(rest,rest));
            for (unsigned i=0;i<ef.h.chain_node_count;i++) idle[i]=d->particles[i].pos;
        }
        if (f==510) check_debug();
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            if (!p->coat || !p->depth) continue;
            EfVec start=d->particles[d->nodes[i].parent_node].pos;
            EfVec seg=ef_sub(p->pos,start);
            max_err=fmaxf(max_err,fabsf(sqrtf(ef_dot(seg,seg))-p->length));
            if (p->inner>=0) {
                int k=i<38;
                assert(k?(p->inner>=63 && p->inner<=67):(p->inner>=39 && p->inner<=43));
                EfParticle *a=d->particles+d->nodes[p->inner].parent_node,*b=d->particles+p->inner;
                EfVec sample=ef_add(a->pos,ef_scale(ef_sub(b->pos,a->pos),p->inner_t));
                gap[k]=fminf(gap[k],ef_dot(ef_sub(p->pos,sample),d->body_forward));
                /* Check all inner knots within the outer span too. */
                float top=d->particles[d->nodes[i].parent_node].fk.y;
                for (int j=k?62:38;j<=(k?67:43);j++) {
                    EfParticle *inner=d->particles+j;
                    if (inner->fk.y<p->fk.y || inner->fk.y>top) continue;
                    float t=(top-inner->fk.y)/(top-p->fk.y);
                    EfVec outer=ef_add(start,ef_scale(seg,t));
                    gap[k]=fminf(gap[k],ef_dot(ef_sub(outer,inner->pos),d->body_forward));
                }
                if (i==146) {
                    EfVec upper=ef_sub(start,d->particles[144].pos);
                    assert(ef_dot(ef_unit(seg,p->axis),ef_unit(upper,p->axis))>.99999f);
                }
            }
            for (unsigned j=0;j<ef.h.collider_count;j++) {
                if (!ef_lower_body(d->colliders[j].bone_index)) continue;
                EfCapsule *c=d->capsules+j;
                float r=c->radius+d->margin;
                assert(fabsf(p->contact_radius[j]-r)<.0001f);
                EfVec v=ef_capsule_delta(c,p->pos);
                penetration=fmaxf(penetration,r-sqrtf(ef_dot(v,v)));
                /* Independently sample interiors, excluding the fixed yoke
                 * inside the padded hip. All mobile endpoints count above. */
                if (j) for (int t=1;t<32;t++) {
                    EfVec delta=ef_capsule_delta(c,ef_add(start,ef_scale(seg,t/32.f)));
                    penetration=fmaxf(penetration,r-sqrtf(ef_dot(delta,delta)));
                }
                if (f<=480 || !(p->contacts&(1u<<j))) continue;
                if (j==4 || j==8) thigh_hits++;
                if (j==6 || j==10) shin_hits++;
                outward=fmaxf(outward,ef_dot(p->velocity,ef_unit(v,p->axis)));
                EfVec dir=ef_unit(seg,p->axis);
                float reach=ef_edge_distance(c,start,dir,p->length);
                EfVec edge=ef_capsule_delta(c,ef_add(start,ef_scale(dir,reach)));
                if (j) penetration=fmaxf(penetration,r-sqrtf(ef_dot(edge,edge)));
                outward=fmaxf(outward,ef_dot(p->velocity,ef_unit(edge,p->axis)));
                if (j && p->region==EF_COAT_BACK)
                    deflection=fmaxf(deflection,idle[i].z-p->pos.z);
            }
        }
    }
    printf("70 deg: thigh/shin hits %u/%u rear push %.3f cm penetration %.7f cm outward %.7f cm/s length error %.7f cm left/right gap %.4f/%.4f cm\n",
           thigh_hits,shin_hits,deflection,penetration,outward,max_err,gap[0],gap[1]);
    assert(thigh_hits && shin_hits && deflection>5 && penetration<.0001f && outward<.0001f && max_err<.0001f);
    assert(gap[0]>=1.999f && gap[1]>=1.999f);
    g_params=saved;
    d->initialized=false;
}

static void check_rear_intrusion(void) {
    EfDynamics *d=&ef.dynamics;
    memcpy(ef.world,ef.rest,sizeof ef.world);
    d->initialized=false;
    ef_simulate(EF_STEP,1);
    unsigned hits=0;
    float min_back=100;
    /* Send each rail through the front hemisphere in a single tick.
     * Isolate each real padded body radius on a vertical axis. */
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        EfParticle *p=d->particles+i;
        if (p->region!=EF_COAT_BACK || p->depth!=3) continue;
        assert(p->side==(i==53?-1:i==77?1:0));
        float radii[32];
        memcpy(radii,p->contact_radius,sizeof radii);
        memset(p->contact_radius,0,sizeof radii);
        for (unsigned j=0;j<ef.h.collider_count;j++) {
            if (!ef_body_collider(d->colliders[j].bone_index)) continue;
            EfCapsule saved=d->capsules[j];
            d->capsules[j]=(EfCapsule){{0,40,0},{0,-80,0},1.f/6400,saved.radius};
            float r=p->contact_radius[j]=radii[j];
            for (int k=1;k<=4;k++) {
                EfVec origin={0,p->length,k*.1f*r};
                p->contacts=0;
                EfVec dir=ef_project(i,i,origin,(EfVec){0,-1,0},-1);
                EfVec pos=ef_add(origin,ef_scale(dir,p->length));
                EfVec v=ef_capsule_delta(d->capsules+j,pos);
                assert(p->contacts==(1u<<j) && ef_dot(v,v)>=r*r);
                assert(ef_dot(v,d->body_forward)<=0 && ef_dot(p->contact_n,d->body_forward)<0);
                if (p->side) assert(p->side*ef_dot(v,d->body_right)>0);
                min_back=fminf(min_back,-ef_dot(v,d->body_forward));
                hits++;
            }
            p->contact_radius[j]=0;
            d->capsules[j]=saved;
        }
        memcpy(p->contact_radius,radii,sizeof radii);
    }
    assert(hits==72);
    /* Deliberately swap rear rails, stretch the center and pull a side
     * seam open. Check that the final length/contact refit keeps order. */
    for (int k=1;k<=5;k++) {
        float tmp=d->particles[50+k].pos.x;
        d->particles[50+k].pos.x=d->particles[74+k].pos.x;
        d->particles[74+k].pos.x=tmp;
        d->particles[56+k].pos.z-=22;
        d->particles[68+k].pos.x+=25;
    }
    ef_hard_seams();
    for (unsigned i=0;i<d->seam_count;i++) {
        EfSeam *link=d->seams+i;
        EfVec delta=ef_sub(d->particles[link->b].pos,d->particles[link->a].pos);
        assert(sqrtf(ef_dot(delta,delta))<=1.05f*link->width);
        if (d->particles[link->a].region==EF_COAT_BACK || d->particles[link->b].region==EF_COAT_BACK)
            assert(ef_dot(delta,d->body_right)>0);
    }
    printf("rear intrusion %u/72, minimum rear clearance from axis %.5f cm\n",hits,min_back);
    d->initialized=false;
}

static float check_basis(const float *m,float scale) {
    float error=0;
    for (int j=0;j<12;j+=4) {
        EfVec v=ef_vec(m+j);
        assert(isfinite(ef_dot(v,v)));
        error=fmaxf(error,fabsf(sqrtf(ef_dot(v,v))-scale));
        for (int k=0;k<j;k+=4) assert(fabsf(ef_dot(v,ef_vec(m+k)))<1e-5f);
    }
    assert(ef_dot(ef_vec(m),ef_cross(ef_vec(m+4),ef_vec(m+8)))>0);
    return error;
}

/* Both triangles of each rear quad, with bind winding. */
static float rear_facing(const EfSeam *link,EfVec forward) {
    const EfDynamics *d=&ef.dynamics;
    int a=link->a,b=link->b,pa=d->nodes[a].parent_node,pb=d->nodes[b].parent_node;
    EfVec upper=ef_sub(d->particles[pb].relative,d->particles[pa].relative);
    EfVec lower=ef_sub(d->particles[b].relative,d->particles[a].relative);
    EfVec left=ef_sub(d->particles[a].relative,d->particles[pa].relative);
    EfVec right=ef_sub(d->particles[b].relative,d->particles[pb].relative);
    return fminf(-ef_dot(ef_unit(ef_cross(upper,left),(EfVec){0}),forward),
                 -ef_dot(ef_unit(ef_cross(lower,right),(EfVec){0}),forward));
}

static void check_rear_motion(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    EfDynamics *d=&ef.dynamics;
    GilbertaFrontendParams saved=g_params;
    g_params.physics_enabled=true;
    d->initialized=false;
    float length=0,tether=0,min_width=1,width=0,gap=100,face=1,skin=1,twist=0,world=0,palette=0,penetration=0;
    float yaw=0,x=0,z=0;
    unsigned flips=0,matrices=0;
    int nodes[EF_MAX_BONES]={0};
    for (unsigned i=0;i<ef.h.chain_node_count;i++) nodes[d->nodes[i].bone_index]=(int)i+1;
    for (int f=0;f<180;f++) {
        float scale=g_params.character_scale=f<90?1:1.25f;
        yaw+=f%45==44?3.14159265f:.32f;
        float c=cosf(yaw),s=sinf(yaw);
        x+=25*s; z+=25*c;
        float pose[16]={c,0,-s,0, 0,1,0,0, s,0,c,0, x,0,z,1};
        for (unsigned i=0;i<GILB_BONE_COUNT_USED;i++) memcpy(rig.bones[i],pose,sizeof pose);
        for (int side=0;side<2;side++) {
            unsigned thigh=side?GILB_BONE_THIGH_R:GILB_BONE_THIGH_L;
            unsigned calf=side?GILB_BONE_CALF_R:GILB_BONE_CALF_L;
            float kick=(side?-70:70)*EF_DEG*sinf(f*.37f);
            float pitch[16]={1,0,0,0, 0,cosf(kick),sinf(kick),0, 0,-sinf(kick),cosf(kick),0, 0,0,0,1};
            ef_mul(rig.bones[thigh],pose,pitch);
            if (f%90>=45) {
                float bend=kick+.65f*(1+cosf(f*.37f));
                pitch[5]=pitch[10]=cosf(bend);
                pitch[6]=sinf(bend);
                pitch[9]=-pitch[6];
            }
            ef_mul(rig.bones[calf],pose,pitch);
        }
        next_frame(&rig,3,actor);
        assert(d->scale==scale);
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            int bone=d->nodes[i].bone_index;
            float *m=ef.world[bone];
            world=fmaxf(world,check_basis(m,scale));
            if (!p->depth) continue;
            EfParticle *parent=d->particles+d->nodes[i].parent_node;
            EfVec seg=ef_sub(p->relative,parent->relative);
            length=fmaxf(length,fabsf(sqrtf(ef_dot(seg,seg))-p->length*scale));
            float span=0;
            int root=i;
            while (d->nodes[root].parent_node>=0) {
                span+=d->particles[root].length;
                root=d->nodes[root].parent_node;
            }
            EfVec offset=ef_sub(p->relative,d->particles[root].relative);
            tether=fmaxf(tether,sqrtf(ef_dot(offset,offset))/(scale*span));
            if (!p->coat) continue;
            for (unsigned j=0;j<ef.h.collider_count;j++) if (ef_lower_body(d->colliders[j].bone_index)) {
                EfVec v=ef_capsule_delta(d->capsules+j,p->pos);
                penetration=fmaxf(penetration,p->contact_radius[j]*scale-sqrtf(ef_dot(v,v)));
                if (d->colliders[j].bone_index!=ef.canonical[GILB_BONE_PELVIS]) {
                    EfVec axis=ef_unit(seg,p->axis);
                    float t=ef_edge_distance(d->capsules+j,parent->pos,axis,p->length*scale);
                    EfVec edge=ef_capsule_delta(d->capsules+j,ef_add(parent->pos,ef_scale(axis,t)));
                    penetration=fmaxf(penetration,p->contact_radius[j]*scale-sqrtf(ef_dot(edge,edge)));
                }
            }
            if (p->region!=EF_COAT_BACK) continue;
            /* A pure swing leaves the axis between expected and actual
             * directions invariant. Measure it on the actual written basis. */
            int b=ef.bones[bone].parent_index;
            float base[16];
            ef_mul(base,ef.world[ef.bones[b].parent_index],ef.local[b]);
            EfVec local=ef_unit(ef_vec(ef.bones[bone].local_pos),p->axis);
            EfFrame before=ef_basis(base),after=ef_basis(ef.world[b]);
            EfVec expected=ef_rotate(&before,local),actual=ef_unit(seg,p->axis);
            assert(ef_dot(ef_rotate(&after,local),actual)>.99999f);
            EfVec axis=ef_cross(expected,actual);
            EfVec coords={ef_dot(before.x,axis),ef_dot(before.y,axis),ef_dot(before.z,axis)};
            EfVec residual=ef_sub(ef_rotate(&after,coords),axis);
            twist=fmaxf(twist,sqrtf(ef_dot(residual,residual)));
        }
        const float *map=(void *)(ef.palette.map+3*EF_PALETTE_SIZE);
        for (unsigned j=0;j<ef.h.skin_bone_count;j++) {
            int i=nodes[ef.remap[j]]-1;
            if (i<0) continue;
            const float *m=map+16*j;
            palette=fmaxf(palette,check_basis(m,scale));
            matrices++;
            if (d->particles[i].region==EF_COAT_BACK) {
                float outward=ef_dot(ef_vec(m+8),d->body_forward)/scale;
                skin=fminf(skin,outward);
                flips+=outward<=0;
            }
        }
        for (unsigned i=0;i<d->seam_count;i++) {
            EfSeam *link=d->seams+i;
            unsigned a=link->a,b=link->b;
            float bind=sqrtf(distance2(ef.rest[d->nodes[a].bone_index]+12,ef.rest[d->nodes[b].bone_index]+12));
            assert(fabsf(link->width-bind)<1e-5f);
            EfVec v=ef_sub(d->particles[b].relative,d->particles[a].relative);
            float ratio=sqrtf(ef_dot(v,v))/(bind*scale);
            min_width=fminf(min_width,ratio);
            width=fmaxf(width,ratio);
            if (d->particles[a].region!=EF_COAT_BACK && d->particles[b].region!=EF_COAT_BACK) continue;
            gap=fminf(gap,ef_dot(v,d->body_right));
            if (d->particles[a].region!=EF_COAT_BACK || d->particles[b].region!=EF_COAT_BACK) continue;
            float out=rear_facing(link,d->body_forward);
            face=fminf(face,out);
            flips+=out<=0;
        }
    }
    printf("180 sprint/turn/kick frames: flips %u min panel/skin dot %.5f/%.5f swing residual %.8f length %.8f cm tether %.7f width %.7f..%.7f gap %.4f cm penetration %.7f cm world/palette norm errors %.8f/%.8f (%u palette samples)\n",
        flips,face,skin,twist,length,tether,min_width,width,gap,penetration,world,palette,matrices);
    assert(!flips && twist<1e-5f && length<.0001f && tether<=1.02f && min_width>=.35f && width<=1.05f);
    assert(gap>0 && penetration<.001f && world<1e-5f && palette<1e-5f && matrices);
    g_params=saved;
    d->initialized=false;
}

static float span_penetration(const EfCapsule *cap,float radius,EfVec a,EfVec b,bool fixed) {
    /* Independently sample interiors. Some fixed yoke anchors start
     * inside the padded hip, so only the free endpoint counts there. */
    EfVec start=ef_capsule_delta(cap,a);
    int first=fixed && ef_dot(start,start)<radius*radius?16:1;
    float penetration=0;
    for (int t=first;t<=16;t++) {
        EfVec v=ef_capsule_delta(cap,ef_add(a,ef_scale(ef_sub(b,a),t/16.f)));
        penetration=fmaxf(penetration,radius-sqrtf(ef_dot(v,v)));
    }
    return penetration;
}

static void check_cart(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    EfDynamics *d=&ef.dynamics;
    GilbertaFrontendParams saved=g_params;
    g_params.physics_enabled=true;
    g_params.character_scale=1;
    assert(g_params.physics_gravity_scale>=1 && g_params.physics_colliders_enabled);
    const int body[]={GILB_BONE_PELVIS,GILB_BONE_SPINE2_CHEST,GILB_BONE_THIGH_L,
                      GILB_BONE_THIGH_R,GILB_BONE_CALF_L,GILB_BONE_CALF_R};
    int coll[ARRAY_LEN(body)];
    for (unsigned k=0;k<ARRAY_LEN(body);k++) {
        unsigned j=0;
        while (j<ef.h.collider_count && d->colliders[j].bone_index!=ef.canonical[body[k]]) j++;
        assert(j<ef.h.collider_count);
        coll[k]=j;
    }
    for (int sign=-1;sign<=1;sign+=2) {
        d->initialized=false;
        float penetration=0,back=100,face=1,width=0,yaw=0,skin=1;
        unsigned flips=0;
        /* Start upright, then knock down onto a moving cart. Cross 90
         * degrees repeatedly, with a constant heading independent of pitch. */
        for (int f=-1;f<120;f++) {
            float pitch=f<0?0:sign*(95-10*cosf(f*6*EF_DEG))*EF_DEG;
            float c=cosf(pitch),s=sinf(pitch),x=sinf(.7f),z=cosf(.7f);
            float pose[16]={z,0,-x,0, x*s,c,z*s,0, x*c,-s,z*c,0, 12*f*x,0,12*f*z,1};
            for (unsigned i=0;i<GILB_BONE_COUNT_USED;i++) memcpy(rig.bones[i],pose,sizeof pose);
            next_frame(&rig,3,actor);
            EfVec forward=ef_vec(pose+8);
            assert(ef_dot(forward,d->body_forward)>.99999f);
            assert(ef_dot(ef_vec(pose+4),d->body_up)>.99999f);
            assert(ef_dot(ef_vec(pose),d->body_right)>.99999f);
            assert(ef_dot(d->yaw_forward,(EfVec){x,0,z})>.99999f);
            yaw=fmaxf(yaw,fabsf(d->yaw_rate));
            if (f<0) continue;
            for (unsigned i=0;i<ef.h.chain_node_count;i++) {
                EfParticle *p=d->particles+i;
                if (!p->coat || !p->depth) continue;
                EfVec start=d->particles[d->nodes[i].parent_node].pos;
                for (unsigned k=0;k<ARRAY_LEN(body);k++) {
                    int j=coll[k];
                    EfCapsule *cap=d->capsules+j;
                    float r=p->contact_radius[j];
                    assert(r>0 && (p->depth==1 || fabsf(r-cap->radius-d->margin)<.0001f));
                    penetration=fmaxf(penetration,span_penetration(cap,r,start,p->pos,p->depth==1));
                }
                if (p->region!=EF_COAT_BACK) continue;
                back=fminf(back,-ef_dot(p->relative,forward));
                const float *map=(void *)(ef.palette.map+3*EF_PALETTE_SIZE);
                for (unsigned j=0;j<ef.h.skin_bone_count;j++) if (ef.remap[j]==d->nodes[i].bone_index) {
                    float out=ef_dot(ef_vec(map+16*j+8),forward);
                    skin=fminf(skin,out);
                    flips+=out<=0;
                }
            }
            for (unsigned i=0;i<d->seam_count;i++) {
                EfSeam *link=d->seams+i;
                EfParticle *a=d->particles+link->a,*b=d->particles+link->b;
                EfVec v=ef_sub(b->relative,a->relative);
                width=fmaxf(width,sqrtf(ef_dot(v,v))/link->width);
                if (a->region==EF_COAT_BACK || b->region==EF_COAT_BACK)
                    assert(ef_dot(v,ef_vec(pose))>0);
                if (a->region!=EF_COAT_BACK || b->region!=EF_COAT_BACK) continue;
                /* A shin can pass between two individually clear rails. */
                for (unsigned k=0;k<ARRAY_LEN(body);k++) {
                    EfCapsule *cap=d->capsules+coll[k];
                    penetration=fmaxf(penetration,span_penetration(cap,cap->radius+d->margin,a->pos,b->pos,false));
                }
                float out=rear_facing(link,forward);
                face=fminf(face,out);
                flips+=out<=0;
            }
        }
        printf("cart %s 120 frames: penetration %.7f cm back %.4f cm yaw %.7f rad/s flips %u panel/skin %.5f/%.5f width %.7f\n",
               sign<0?"supine":"prone",penetration,back,yaw,flips,face,skin,width);
        assert(penetration<.001f && back>0 && yaw<.0001f && !flips && width<=1.05f);
    }
    g_params=saved;
    d->initialized=false;
}

static void check_yoke_contact(void) {
    EfDynamics *d=&ef.dynamics;
    memcpy(ef.world,ef.rest,sizeof ef.world);
    d->initialized=false;
    ef_simulate(EF_STEP,1);
    /* Force the failure geometries even if a particular stride never
     * reaches an upper hemisphere. Isolate each padded torso capsule. */
    EfParticle *p=d->particles+57;
    EfParticle saved=*p;
    for (int j=0;j<=2;j+=2) {
        memset(p->contact_radius,0,sizeof p->contact_radius);
        float r=p->contact_radius[j]=saved.contact_radius[j];
        const EfCapsule *cap=d->capsules+j;
        EfVec top=ef_add(cap->start,cap->segment);
        EfVec origin=ef_add(top,(EfVec){0,p->length+.35f*r,-.5f*r});
        p->contacts=0;
        EfVec dir=ef_project(57,57,origin,(EfVec){0,-1,0},-1);
        EfVec delta=ef_capsule_delta(cap,ef_add(origin,ef_scale(dir,p->length)));
        assert(p->contacts==(1u<<j) && ef_dot(delta,delta)>=r*r);
        assert(fabsf(ef_dot(p->contact_n,d->body_up))<1e-6f && dir.z<0 && dir.y<0);
    }
    *p=saved;
    /* A seam can hand the refit a vertical segment with a contact bit
     * already set. This bypasses the ordinary bend cone at every depth. */
    for (unsigned i=0;i<ef.h.chain_node_count;i++) {
        p=d->particles+i;
        if (!p->coat || !p->depth || p->inner>=0) continue;
        saved=*p;
        EfVec parent=d->particles[d->nodes[i].parent_node].pos;
        p->contacts=1;
        p->pos=ef_add(parent,ef_scale(d->body_up,p->length));
        ef_refit(i);
        EfVec dir=ef_unit(ef_sub(p->pos,parent),p->axis);
        assert(ef_dot(dir,d->body_up)<=(p->depth==1?.15001f:.35001f));
        *p=saved;
    }
    d->initialized=false;
    puts("PASS hip/chest radial push and vertical contact refit at all five depths");
}

/* The captured palette stores model-space deltas. Rotate the T-pose
 * about Z, then swing the lowered arm about X in the chest frame. */
static void pose_arms(GilbertaGpuBoneUbo *rig,float stride,float raised) {
    const float *chest=rig->bones[GILB_BONE_SPINE2_CHEST];
    for (int side=0;side<2;side++) {
        unsigned upper=side?GILB_BONE_UPPERARM_R:GILB_BONE_UPPERARM_L;
        float sign=side?1.f:-1.f;
        for (int joint=0;joint<2;joint++) {
            float t=side?raised:0;
            float z=(sign*82-t*(joint?252:147))*EF_DEG;
            float x=(sign*35*stride-t*(joint?0:15))*EF_DEG;
            float y=t*(joint?20:0)*EF_DEG;
            float rz[16]={cosf(z),sinf(z),0,0, -sinf(z),cosf(z),0,0, 0,0,1,0, 0,0,0,1};
            float rx[16]={1,0,0,0, 0,cosf(x),sinf(x),0, 0,-sinf(x),cosf(x),0, 0,0,0,1};
            float ry[16]={cosf(y),0,-sinf(y),0, 0,1,0,0, sinf(y),0,cosf(y),0, 0,0,0,1};
            float arm[16],local[16];
            ef_mul(arm,rx,rz);
            ef_mul(local,ry,arm);
            ef_mul(rig->bones[upper+joint],chest,local);
        }
        memcpy(rig->bones[upper+2],rig->bones[upper+1],64);
    }
}

static unsigned coat_arm_contacts(void) {
    EfDynamics *d=&ef.dynamics;
    unsigned hits=0;
    for (unsigned j=0;j<ef.h.collider_count;j++) {
        unsigned bone=d->colliders[j].bone_index;
        if (bone!=ef.canonical[GILB_BONE_UPPERARM_L] && bone!=ef.canonical[GILB_BONE_UPPERARM_R] &&
            bone!=ef.canonical[GILB_BONE_FOREARM_L] && bone!=ef.canonical[GILB_BONE_FOREARM_R]) continue;
        for (unsigned i=0;i<ef.h.chain_node_count;i++)
            if (d->particles[i].coat && (d->particles[i].contacts&(1u<<j))) hits++;
    }
    return hits;
}

static void check_run_stop(GilbertaGpuBoneUbo rig,CmdBindState *actor,bool arms_down) {
    EfDynamics *d=&ef.dynamics;
    GilbertaFrontendParams saved=g_params;
    g_params.physics_enabled=true;
    g_params.physics_wind_strength=0;
    g_params.character_scale=1;
    d->initialized=false;
    float peak[2]={-1,-1},settled=-1,speed=0,width=0,penetration=0,stop_speed=0;
    unsigned contacts=0,arm_hits=0;
    /* One full left/right stride sampled at 30 Hz, then hold the stopped
     * pose. Exercise FK, all eight substeps and the actual bone writeback. */
    enum { STEPS=18 };
    for (int f=-30;f<=STEPS+120;f++) {
        bool running=f>0 && f<=STEPS;
        float phase=running?f*(360.f/STEPS)*EF_DEG:0;
        float stride=sinf(phase),bob=stride*stride;
        float pitch=running?(12+5*bob)*EF_DEG:0,roll=9*EF_DEG*stride;
        float c=cosf(pitch),s=sinf(pitch),u=cosf(roll),v=sinf(roll);
        float z=850.f/30*fmaxf(0,fminf(f,STEPS));
        float pose[16]={u,v*c,v*s,0, -v,u*c,u*s,0, 0,-s,c,0, 3*stride,6*bob,z,1};
        for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) memcpy(rig.bones[j],pose,sizeof pose);
        float counter[16]={u,-v,0,0, v,u,0,0, 0,0,1,0, 0,0,0,1};
        ef_mul(rig.bones[GILB_BONE_SPINE2_CHEST],pose,counter);
        for (int side=0;side<2;side++) {
            float kick=(side?-65:65)*EF_DEG*stride;
            float leg[16]={1,0,0,0, 0,cosf(kick),sinf(kick),0, 0,-sinf(kick),cosf(kick),0, 0,0,0,1};
            ef_mul(rig.bones[side?GILB_BONE_THIGH_R:GILB_BONE_THIGH_L],pose,leg);
            ef_mul(rig.bones[side?GILB_BONE_CALF_R:GILB_BONE_CALF_L],pose,leg);
        }
        if (arms_down) pose_arms(&rig,stride,0);
        next_frame(&rig,3,actor);
        arm_hits+=coat_arm_contacts();
        if (arms_down && !running) {
            assert(ef_joint(GILB_BONE_FOREARM_R)[13]<ef_joint(GILB_BONE_UPPERARM_R)[13]-21);
            assert(ef_joint(GILB_BONE_FOREARM_L)[13]<ef_joint(GILB_BONE_UPPERARM_L)[13]-21);
            assert(fabsf(ef_joint(GILB_BONE_HAND_R)[12]+19)<1 && fabsf(ef_joint(GILB_BONE_HAND_L)[12]-19)<1);
        }
        assert(ef_dot(d->body_up,ef_vec(pose+4))>.99999f);
        speed=fmaxf(speed,d->motion.z);
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            if (!p->coat || !p->depth) continue;
            int parent=d->nodes[i].parent_node,k=p->depth>1;
            EfVec dir=ef_unit(ef_sub(p->relative,d->particles[parent].relative),p->axis);
            float up=ef_dot(dir,d->body_up);
            peak[k]=fmaxf(peak[k],up);
            assert(up<=(k?.36f:.15f));
            const float *m=ef.world[d->nodes[parent].bone_index];
            int bone=d->nodes[i].bone_index;
            EfVec actual=ef_sub(ef_vec(ef.world[bone]+12),ef_vec(m+12));
            assert(ef_dot(ef_unit(actual,p->axis),dir)>.99999f);
            if (!k) {
                EfFrame basis=ef_basis(m);
                EfVec local=ef_unit(ef_vec(ef.bones[bone].local_pos),p->axis);
                assert(ef_dot(ef_rotate(&basis,local),dir)>.99999f);
                if (running && p->contacts) contacts++;
            }
            for (unsigned j=0;j<ef.h.collider_count;j++) if (ef_body_collider(d->colliders[j].bone_index))
                penetration=fmaxf(penetration,span_penetration(d->capsules+j,p->contact_radius[j],
                                      d->particles[parent].pos,p->pos,!k));
            if (f>STEPS+90) {
                settled=fmaxf(settled,up);
                stop_speed=fmaxf(stop_speed,sqrtf(ef_dot(p->velocity,p->velocity)));
                assert(up<-.75f);
            }
        }
        for (unsigned i=0;i<d->seam_count;i++) {
            EfSeam *link=d->seams+i;
            EfVec v=ef_sub(d->particles[link->b].relative,d->particles[link->a].relative);
            width=fmaxf(width,sqrtf(ef_dot(v,v))/link->width);
        }
    }
    printf("two-step run (%s) %.2f cm/s: %u yoke contacts, %u arm contacts, max up %.7f/%.5f settled %.5f at %.3f cm/s width %.7f penetration %.7f cm\n",
           arms_down?"arms down":"T-pose",speed,contacts,arm_hits,peak[0],peak[1],settled,stop_speed,width,penetration);
    assert(!arm_hits && speed>800 && contacts && width<=1.05f && penetration<.001f && stop_speed<2);
    g_params=saved;
    d->initialized=false;
}

static void check_preview(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    GilbertaFrontendParams saved=g_params;
    EfDynamics *d=&ef.dynamics;
    g_params.physics_enabled=true;
    g_params.physics_wind_strength=0;
    g_params.character_scale=1;
    enum { FRAMES=61 };
    EfVec (*control)[EF_MAX_BONES]=calloc(FRAMES,sizeof *control);
    assert(control);
    float drag=0,peak=-1,settled=-1,norm=0;
    unsigned hits=0,flips=0;
    /* Compare identical entry and settling frames with the arm down
     * versus raised. The hand starts behind the head, drops and returns. */
    for (int raised=0;raised<2;raised++) {
        d->initialized=false;
        g_telemetry.in_ui_preview_pass=false;
        for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) rig.bones[j][14]=0;
        pose_arms(&rig,0,0);
        next_frame(&rig,3,actor);
        for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) rig.bones[j][14]+=10;
        next_frame(&rig,3,actor);
        assert(d->motion.z>0);
        g_telemetry.in_ui_preview_pass=true;
        for (int f=0;f<FRAMES;f++) {
            float lift=raised?fminf(1,fabsf(f-12.f)/12):0;
            pose_arms(&rig,0,lift);
            next_frame(&rig,3,actor);
            if (!f) {
                check_reset();
                assert(d->ui_preview && !ef_dot(d->motion,d->motion) && !d->yaw_rate);
            } else assert(d->translation.elapsed>0);
            if (lift==1) {
                const float *hand=ef_joint(GILB_BONE_HAND_R),*head=ef_joint(GILB_BONE_HEAD);
                assert(ef_joint(GILB_BONE_FOREARM_R)[13]>head[13]);
                assert(hand[13]>head[13] && hand[14]<head[14]-8 && fabsf(hand[12]-head[12])<6);
            }
            hits+=coat_arm_contacts();
            for (unsigned i=0;i<ef.h.chain_node_count;i++) {
                EfParticle *p=d->particles+i;
                if (!p->coat) continue;
                const float *m=ef.world[d->nodes[i].bone_index];
                norm=fmaxf(norm,check_basis(m,1));
                EfVec pos=ef_vec(m+12),offset=ef_sub(pos,p->pos);
                assert(ef_dot(offset,offset)<1e-6f);
                if (!raised) control[f][i]=pos;
                else {
                    EfVec delta=ef_sub(pos,control[f][i]);
                    drag=fmaxf(drag,sqrtf(ef_dot(delta,delta)));
                }
                if (!p->depth) continue;
                EfVec seg=ef_sub(pos,d->particles[d->nodes[i].parent_node].pos);
                float up=ef_dot(ef_unit(seg,p->axis),d->body_up);
                peak=fmaxf(peak,up);
                if (f>=50) settled=fmaxf(settled,up);
            }
            for (unsigned i=0;i<d->seam_count;i++) {
                EfSeam *s=d->seams+i;
                if (d->particles[s->a].region==EF_COAT_BACK && d->particles[s->b].region==EF_COAT_BACK)
                    flips+=rear_facing(s,d->body_forward)<=0;
            }
        }
    }
    free(control);
    printf("Save Select: arm contacts %u, coat drag %.7f cm, flips %u, max up %.5f settled %.5f norm error %.8f\n",
           hits,drag,flips,peak,settled,norm);
    assert(!hits && drag<.0001f && !flips && peak<0 && settled<-.75f && norm<1e-5f);

    /* Slot changes without a UI flag edge: a short teleport, then a
     * chest-only rotation with a stationary pelvis. */
    for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) rig.bones[j][12]+=50;
    next_frame(&rig,3,actor);
    check_reset();
    next_frame(&rig,3,actor);
    float *chest=rig.bones[GILB_BONE_SPINE2_CHEST];
    chest[0]=chest[10]=0; chest[2]=-1; chest[8]=1;
    next_frame(&rig,3,actor);
    check_reset();
    /* A scaled mirror must retain its handedness and heading through
     * FK and chain writeback, with no extra scale or detached rails. */
    float mirror[16]={0,0,1.2f,0, 0,1.4f,0,0, .8f,0,0,0, 50,0,20,1};
    for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) memcpy(rig.bones[j],mirror,sizeof mirror);
    pose_arms(&rig,0,1);
    for (int f=0;f<10;f++) {
        next_frame(&rig,3,actor);
        if (!f) check_reset();
        assert(d->yaw_forward.x>.99999f && !coat_arm_contacts());
        for (unsigned i=0;i<ef.h.chain_node_count;i++) if (d->particles[i].coat) {
            float m[16];
            memcpy(m,ef.world[d->nodes[i].bone_index],sizeof m);
            for (int k=0;k<3;k++) m[k]=-m[k]; /* account for the expected reflection */
            assert(check_basis(m,1)<1e-5f);
            EfVec delta=ef_sub(ef_vec(m+12),d->particles[i].pos);
            assert(ef_dot(delta,delta)<1e-6f);
        }
    }
    g_telemetry.in_ui_preview_pass=false;
    assert(ef_fk(&rig,4,actor,NULL)); /* exit between two passes of one host frame */
    check_reset();
    assert(!d->ui_preview);
    puts("PASS preview entry/exit, slot translation, chest snap and scaled mirrored FK");
    g_params=saved;
    d->initialized=false;
}

static void check_coat(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    EfDynamics *d=&ef.dynamics;
    float wind=g_params.physics_wind_strength;
    g_params.physics_wind_strength=0;
    g_params.physics_enabled=true;
    d->initialized=false;
    assert(d->seam_count==30 && d->nodes[98].gravity_scale==.28f);
    float peak=0,settled=0,trail=0,swerve=0,after=0,width_err=0,turn=0,penetration=0;
    float z=0,yaw=0;
    EfVec idle_pos[EF_MAX_BONES]={0};
    unsigned curves=0;
    for (int frame=0;frame<=240;frame++) {
        if (frame>=30 && frame<75) z+=15;
        if (frame>=60 && frame<75) yaw+=.1f;
        for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) {
            float *m=rig.bones[j];
            m[0]=m[10]=cosf(yaw);
            m[2]=-sinf(yaw);m[8]=-m[2];m[14]=z;
        }
        next_frame(&rig,3,actor);
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            assert(isfinite(ef_dot(p->pos,p->pos)) && isfinite(ef_dot(p->velocity,p->velocity)));
            if (!p->coat || !p->depth) continue;
            float speed=sqrtf(ef_dot(p->velocity,p->velocity));
            peak=fmaxf(peak,speed);
            if (frame>=230) settled=fmaxf(settled,speed);
            if (frame==76) after=fmaxf(after,speed);
            if (frame==29) idle_pos[i]=p->relative;
            EfVec diff=ef_sub(ef_turn(p->relative,cosf(yaw),-sinf(yaw)),idle_pos[i]);
            if (frame>=30 && frame<60) trail=fmaxf(trail,-diff.z);
            if (frame>=60 && frame<90) swerve=fmaxf(swerve,fabsf(diff.x));
            turn=fmaxf(turn,fabsf(d->yaw_rate));
            for (unsigned j=0;j<ef.h.collider_count;j++) {
                if (!p->contact_radius[j]) continue;
                EfVec v=ef_capsule_delta(d->capsules+j,p->pos);
                penetration=fmaxf(penetration,p->contact_radius[j]*d->scale-sqrtf(ef_dot(v,v)));
            }
        }
        for (unsigned i=0;i<d->seam_count;i++) {
            EfSeam *s=d->seams+i;
            EfVec v=ef_sub(d->particles[s->a].pos,d->particles[s->b].pos);
            width_err=fmaxf(width_err,sqrtf(ef_dot(v,v))-s->width);
        }
        /* Opposite signed bends along the same center panel. */
        float lo=0,hi=0;
        for (int i=57;i<=61;i++) {
            EfParticle *p=d->particles+i;
            EfVec seg=ef_unit(ef_sub(p->pos,d->particles[i-1].pos),p->axis);
            float bend=ef_cross(p->axis,seg).x;
            lo=fminf(lo,bend); hi=fmaxf(hi,bend);
        }
        if (frame>=30 && frame<100 && lo<-.04f && hi>.04f) curves++;
    }
    printf("coat seams=%u trail=%.2f cm turn=%.2f rad/s lateral=%.2f cm S-frames=%u peak/stop/settled=%.2f/%.2f/%.3f cm/s seam stretch=%.2f cm penetration=%.4f cm\n",
           d->seam_count,trail,turn,swerve,curves,peak,after,settled,width_err,penetration);
    assert(width_err<3 && penetration<.001f);
    assert(trail>5 && swerve>5 && turn>2 && curves && after>10 && settled<2 && peak<900);
    /* Falling at 450 cm/s raises the hem relative to an identical settled
     * pose. Exercise arm-mounted sleeves and the moving body capsules too. */
    float idle=d->particles[61].relative.y;
    float sleeve_drop=d->particles[99].fk.y-d->particles[99].pos.y;
    for (int f=1;f<=20;f++) {
        for (unsigned j=0;j<GILB_BONE_COUNT_USED;j++) rig.bones[j][13]=-15.f*f;
        float arm=.6f*sinf(f*.16f);
        for (unsigned j=GILB_BONE_UPPERARM_R;j<=GILB_BONE_HAND_R;j++) {
            float *m=rig.bones[j];
            m[0]=cosf(yaw)*cosf(arm); m[1]=sinf(arm); m[2]=-sinf(yaw)*cosf(arm);
            m[4]=-cosf(yaw)*sinf(arm); m[5]=cosf(arm); m[6]=sinf(yaw)*sinf(arm);
        }
        next_frame(&rig,3,actor);
        for (int i=122;i<134;i++) {
            EfParticle *p=d->particles+i;
            EfVec diff=ef_sub(p->pos,ef_vec(ef.world[d->nodes[i].bone_index]+12));
            assert(ef_dot(diff,diff)<.00001f);
        }
    }
    float lift=d->particles[61].relative.y-idle;
    printf("fall lift %.3f cm, sleeve drop %.3f cm, moving arm FK passed\n",lift,sleeve_drop);
    assert(lift>.1f && lift<15 && sleeve_drop>.1f);
    g_params.physics_wind_strength=wind;
    g_params.physics_enabled=false;
}

/* Exact 30 Hz actor transforms held for four or five 144 Hz frames.
 * Drive the solver directly so QPC and GPU scheduling cannot skew dt. */
static void check_stepped_pose(bool sway) {
    EfDynamics *d=&ef.dynamics;
    float wind=g_params.physics_wind_strength;
    if (!sway) g_params.physics_wind_strength=0;
    d->initialized=false;
    d->time=0;
    float x=0,z=0,yaw=0,idle=0,lo=1e6f,hi=0,ylo=1e6f,yhi=0;
    float trail_min=1e6f,trail_max=-1e6f,hem_y=-1e6f,angle=0,seam=0,penetration=0;
    float speed_jump=0,last_speed=0,drift=0,last_trail=0,hair_jump=0,hold_delta=0;
    float center_min=180,center_max=0,hold_speed=0,hold_yaw=0,last_yaw=0;
    unsigned reversals=0;
    float deflection[2]={0},armored_max=0;
    unsigned samples=0;
    EfVec settled[4];
    /* Matched inner front and side rails, excluding the two followers. */
    static const unsigned tip[]={43,73,67,49};
    EfVec last_hair={0};
    for (int frame=0;frame<=7*144;frame++) {
        int tick=frame*30/144;
        bool step=frame && tick!=(frame-1)*30/144;
        /* Idle, straight sprint, turning sprint, then a half-turn and stop. */
        if (step && tick>30 && tick<=150) {
            if (tick>90) yaw+=4.f/30;
            x+=20*sinf(yaw);
            z+=20*cosf(yaw);
        }
        if (step && tick==151) yaw+=3.14159265f;
        float c=cosf(yaw),s=sinf(yaw);
        float transform[16]={c,0,-s,0, 0,1,0,0, s,0,c,0, x,0,z,1};
        if (sway && tick>30 && tick<=150) {
            float a=.065f*sinf(tick*.42f);
            float tilt[16]={1,0,0,0, 0,cosf(a),sinf(a),0, 0,-sinf(a),cosf(a),0, 0,0,0,1};
            float pose[16];
            ef_mul(pose,transform,tilt);
            memcpy(transform,pose,sizeof pose);
        }
        for (unsigned i=0;i<ef.h.bone_count;i++) ef_mul(ef.world[i],transform,ef.rest[i]);
        ef_simulate(1.f/144,1);
        float speed=sqrtf(ef_dot(d->motion,d->motion));
        assert(isfinite(speed) && isfinite(d->yaw_rate) && fabsf(d->yaw_rate)<=4.0001f);
        if (frame==5*144+8) assert(speed>599); /* still in the idle grace period */
        if (frame==5*144+10) assert(speed<550 && speed>450);
        EfVec hem=d->particles[61].relative;
        EfVec hair=d->particles[6].relative;
        EfVec local_hair={c*hair.x-s*hair.z,hair.y,s*hair.x+c*hair.z};
        if (frame==144 || (frame>=4*144 && frame<=5*144)) {
            for (unsigned j=0;j<ARRAY_LEN(tip);j++) {
                EfParticle *p=d->particles+tip[j];
                assert(p->region==(j<2?EF_COAT_LEFT:EF_COAT_RIGHT));
                EfVec local=ef_turn(p->relative,c,-s);
                if (frame==144) settled[j]=local;
                else {
                    EfVec delta=ef_sub(local,settled[j]);
                    deflection[j/2]+=sqrtf(ef_dot(delta,delta));
                }
            }
            if (frame>144) samples+=2;
        }
        /* Mean rearward displacement of the eight hem tips from settled
         * idle. The center panel already flares ~39 degrees in the GPK. */
        float rear=0;
        unsigned tips=0;
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            if (!p->coat || p->child>=0 || i==146) continue;
            rear-=s*p->relative.x+c*p->relative.z;
            tips++;
        }
        assert(tips==8);
        rear/=tips;
        if (frame==144) idle=rear;
        float trail=rear-idle;
        if (frame>=2*144 && frame<=5*144) {
            lo=fminf(lo,speed); hi=fmaxf(hi,speed);
            speed_jump=fmaxf(speed_jump,fabsf(speed-last_speed));
            trail_min=fminf(trail_min,trail); trail_max=fmaxf(trail_max,trail);
            if (step) hold_delta=0;
            else {
                float delta=trail-last_trail;
                drift=fmaxf(drift,fabsf(delta));
                hold_speed=fmaxf(hold_speed,fabsf(speed-last_speed));
                hold_yaw=fmaxf(hold_yaw,fabsf(d->yaw_rate-last_yaw));
                /* Ignore sub-0.05 mm changes as knee contacts engage and
                 * release. The separate 0.5 mm drift limit still applies. */
                if (!sway && fabsf(delta)>.005f) {
                    if (delta*hold_delta<0) reversals++;
                    hold_delta=delta;
                }
            }
            EfVec panel=ef_sub(hem,d->particles[56].relative);
            float lean=atan2f(-s*panel.x-c*panel.z,-panel.y)*57.29578f;
            center_min=fminf(center_min,lean); center_max=fmaxf(center_max,lean);
            if (frame>=4*144) {
                ylo=fminf(ylo,d->yaw_rate); yhi=fmaxf(yhi,d->yaw_rate);
            }
        }
        if (frame>144) {
            EfVec diff=ef_sub(local_hair,last_hair);
            hair_jump=fmaxf(hair_jump,sqrtf(ef_dot(diff,diff)));
        }
        last_hair=local_hair;
        last_speed=speed;
        last_yaw=d->yaw_rate;
        last_trail=trail;
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            assert(isfinite(ef_dot(p->pos,p->pos)) && isfinite(ef_dot(p->velocity,p->velocity)));
            assert(isfinite(ef_dot(p->frame.x,ef_cross(p->frame.y,p->frame.z))));
            if (!p->depth) continue;
            if (p->coat) {
                if (p->child<0) hem_y=fmaxf(hem_y,p->relative.y);
                EfVec v=ef_sub(p->relative,d->particles[d->nodes[i].parent_node].relative);
                float lift=atan2f(hypotf(v.x,v.z),-v.y)/EF_DEG;
                angle=fmaxf(angle,lift);
                if (p->region==EF_COAT_RIGHT) armored_max=fmaxf(armored_max,lift);
                if (!p->contact_chain && p->inner<0)
                    assert(lift<=g_params.physics_max_coat_angle_deg+.001f);
            }
            for (unsigned j=0;j<ef.h.collider_count;j++) {
                if (!p->contact_radius[j]) continue;
                EfVec v=ef_capsule_delta(d->capsules+j,p->pos);
                penetration=fmaxf(penetration,p->contact_radius[j]*d->scale-sqrtf(ef_dot(v,v)));
            }
        }
        for (unsigned i=0;i<d->seam_count;i++) {
            EfSeam *link=d->seams+i;
            EfVec v=ef_sub(d->particles[link->a].pos,d->particles[link->b].pos);
            seam=fmaxf(seam,sqrtf(ef_dot(v,v))-link->width);
        }
    }
    printf("144/30 %s speed %.4f..%.4f max jump %.4f yaw %.4f..%.4f trail %.3f..%.3f hold drift %.4f hair jump %.4f hem y %.3f angle %.2f seam %.4f penetration %.6f\n",
        sway?"wind+pitch":"level",lo,hi,speed_jump,ylo,yhi,trail_min,trail_max,drift,hair_jump,hem_y,angle,seam,penetration);
    printf("center tilt %.2f..%.2f deg, held speed/yaw delta %.6f/%.6f, stop speed/yaw %.6f/%.6f\n",
        center_min,center_max,hold_speed,hold_yaw,last_speed,last_yaw);
    if (!sway) printf("level held-pose hem reversals %u\n",reversals);
    printf("turning deflection left %.4f right %.4f cm, max armored lift %.4f deg\n",
           deflection[0]/samples,deflection[1]/samples,armored_max);
    assert(samples && deflection[1]>0 && deflection[1]<deflection[0]);
    assert(lo>599 && hi<601 && speed_jump<.1f && ylo>3.99f && yhi<=4.0001f);
    assert(hold_speed<.001f && hold_yaw<.001f && last_speed<.01f && fabsf(last_yaw)<.001f);
    assert(trail_min>10 && trail_max<22 && center_min>20 && center_max<36);
    assert(hem_y<0 && angle<45 && seam<.5f && penetration<.001f);
    assert(sway?(drift<.15f && hair_jump<6):(!reversals && drift<.05f && hair_jump<2));
    g_params.physics_wind_strength=wind;
    d->initialized=false;
}

static void check_idle(bool squat,bool uneven) {
    EfDynamics *d=&ef.dynamics;
    d->initialized=false;
    d->time=0;
    float elapsed=0,peak=0,penetration=0,drive=0,turn=0,width=0;
    unsigned zero=0,hits=0,worst=0;
    EfVec previous[EF_MAX_BONES]={0};
    /* 240 Hz integration gives 1/2 steps at 144 Hz. Alternate a short
     * and long frame at the same mean rate to cover zero-step presents. */
    for (int frame=0;frame<=432+180;frame++) {
        float dt=uneven?(frame&1?1.f/300:2.f/144-1.f/300):1.f/144;
        elapsed+=dt;
        float phase=floorf(elapsed*30)*.32f;
        float yaw=.00045f*sinf(phase),c=cosf(yaw),s=sinf(yaw);
        float pose[16]={c,0,-s,0, 0,1,0,0, s,0,c,0, 0,.14f*cosf(phase),0,1};
        for (unsigned i=0;i<ef.h.bone_count;i++) {
            int parent=ef.bones[i].parent_index;
            ef_mul(ef.world[i],parent<0?pose:ef.world[parent],ef.local[i]);
            int slot=ef.bones[i].canonical_slot;
            if (slot==GILB_BONE_SPINE2_CHEST) ef.world[i][13]+=.04f*sinf(phase);
            if (!squat) continue;
            float pitch=(slot==GILB_BONE_THIGH_L || slot==GILB_BONE_THIGH_R)?-105:
                        (slot==GILB_BONE_CALF_L || slot==GILB_BONE_CALF_R)?38:0;
            if (!pitch) continue;
            float a=pitch*EF_DEG;
            float bend[16]={1,0,0,0, 0,cosf(a),sinf(a),0, 0,-sinf(a),cosf(a),0, 0,0,0,1};
            float basis[16];
            ef_mul(basis,pose,bend);
            memcpy(ef.world[i],basis,48);
        }
        float time=d->time;
        ef_simulate(dt,1);
        if (frame<432) continue;
        ef_pose_chains();
        if (frame>432) zero+=d->time==time;
        drive=fmaxf(drive,sqrtf(ef_dot(d->motion,d->motion)));
        turn=fmaxf(turn,fabsf(d->yaw_rate));
        for (unsigned i=0;i<ef.h.chain_node_count;i++) {
            EfParticle *p=d->particles+i;
            if (!p->coat) continue;
            /* Compare the written bones in the pelvis frame. Breathing
             * translates the whole actor even when the hem is settled. */
            EfVec actual=ef_vec(ef.world[d->nodes[i].bone_index]+12);
            EfVec error=ef_sub(actual,p->pos);
            assert(ef_dot(error,error)<1.e-8f);
            EfVec local=ef_turn(ef_sub(actual,d->pelvis),c,-s);
            EfVec diff=ef_sub(local,previous[i]);
            previous[i]=local;
            if (frame==432) continue;
            float jump=sqrtf(ef_dot(diff,diff));
            if (jump>peak) {peak=jump;worst=i;}
            if (!p->depth) continue;
            hits+=p->contacts!=0;
            for (unsigned j=0;j<ef.h.collider_count;j++) if (p->contact_radius[j]>0)
                penetration=fmaxf(penetration,span_penetration(d->capsules+j,p->contact_radius[j],
                    d->particles[d->nodes[i].parent_node].pos,p->pos,p->depth==1));
        }
        for (unsigned i=0;i<d->seam_count;i++) {
            EfSeam *link=d->seams+i;
            EfVec v=ef_sub(d->particles[link->b].relative,d->particles[link->a].relative);
            width=fmaxf(width,sqrtf(ef_dot(v,v))/link->width);
        }
    }
    printf("Idle %s 180 frames 144 Hz (%u zero): jump %.7f cm node %u, drive %.5f yaw %.6f, %u contacts, penetration %.7f cm, seam %.5f\n",
           squat?"squat":"standing",zero,peak,worst,drive,turn,hits,penetration,width);
    assert((zero>0)==uneven && hits && !drive && !turn && peak<.02f && penetration==0 && width<=1.05f);
    d->initialized=false;
}

static void check_fingers(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    EfVec relaxed[2][5]={0};
    unsigned count=0;
    next_frame(&rig,2,actor);
    for (unsigned i=0;i<ef.h.bone_count;i++) {
        unsigned code=ef.finger[i];
        if (!code) continue;
        count++;
        if ((code&15)%3) continue;
        relaxed[code>>4][(code&15)/3-1]=ef_vec(ef.world[i]+12);
        assert(ef.world[i][13]<ef.rest[i][13]);
    }
    assert(count==30);
    const char *names[]={"R_Hand","R_Palm","R_IndexF1","R_MiddleF1","R_Thumb1"};
    const float rest[][3]={{-60.945f,41.817f,-.248f},{-61.973f,41.201f,.060f},
        {-68.131f,41.466f,1.985f},{-68.228f,41.737f,.278f},{-61.851f,40.913f,1.372f}};
    for (unsigned j=0;j<ARRAY_LEN(names);j++) {
        unsigned i=0;
        while (i<ef.h.bone_count && strcmp(ef.bones[i].name,names[j])) i++;
        assert(i<ef.h.bone_count && distance2(ef.rest[i]+12,rest[j])<.002f*.002f);
    }
    for (int j=0;j<10;j++) {
        ef.held_frame[0]=ef.held_frame[1]=test_frame+1;
        next_frame(&rig,2,actor);
    }
    /* Check the handle runs between the knuckles and the folded distal
     * joints, with the finger pads and opposed thumb on opposite sides. */
    for (unsigned i=0;i<ef.h.bone_count;i++) {
        unsigned code=ef.finger[i],hand=code>>4,joint=code&15;
        if (!code) continue;
        EfVec center=ef_add(ef_vec(actor->mount[hand]),ef_vec(actor->mount_delta[hand]));
        EfVec v=ef_sub(ef_vec(ef.world[i]+12),center);
        float outside=hand?v.x:-v.x;
        if (joint==3) assert(outside<-1 && v.y<-2);
        if (joint>=4 && joint<=12) {
            if (joint%3==1) assert(v.y>2);
            if (joint%3==2) assert(outside>2);
            if (!(joint%3)) assert(v.y<-1.8f);
        }
    }
    float inward=100,oppose=100;
    for (unsigned i=0;i<ef.h.bone_count;i++) {
        unsigned code=ef.finger[i];
        if (!code || (code&15)%3) continue;
        unsigned digit=(code&15)/3-1;
        EfVec diff=ef_sub(relaxed[code>>4][digit],ef_vec(ef.world[i]+12));
        if (digit) inward=fminf(inward,diff.y);
        else oppose=fminf(oppose,diff.z);
        assert(diff.y>0);
    }
    printf("30 finger joints: min inward %.3f cm, thumb opposition %.3f cm\n",inward,oppose);
    assert(inward>1 && oppose>1);
    for (int j=0;j<40;j++) next_frame(&rig,2,actor);
    assert(ef.grip[0]<.001f && ef.grip[1]<.001f);
}

static unsigned forwarded;
static void test_draw(VkCommandBuffer cmd,uint32_t count,uint32_t instances,uint32_t first,int32_t offset,uint32_t base) {
    assert(cmd && count==24 && instances==1 && !first && !offset && !base);
    forwarded++;
}

static void test_copy(VkCommandBuffer cmd,VkBuffer buf,VkImage image,uint32_t layout,
                      uint32_t count,const VkBufferImageCopy *copy) {
    (void)cmd;(void)buf;(void)image;(void)layout;(void)count;(void)copy;
}

static void check_weapon(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    /* w00/001 first real restart strip. Simulate the host's live mappings,
     * descriptor lookup and both draw orders without submitting test data. */
    unsigned char bytes[4096]={0};
    const uint16_t ids[]={0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,65535};
    memcpy(bytes,ids,sizeof ids);
    MemoryRecord *mr=memory_record(901,true);
    *mr=(MemoryRecord){901,sizeof bytes,0,sizeof bytes,bytes,true};
    *buffer_record(902,true)=(BufferRecord){902,901,0,sizeof bytes};
    for (unsigned i=0;i<ARRAY_LEN(weapon_strips);i++) if (weapon_strips[i].count==24) {
        weapon_start[24]=i+1;
        break;
    }
    weapon_mask[24]=1ull<<16;
    *pipe_record(903,true)=(PipelineMeta){.pipeline=903,.stride=16,.depth_test_enable=true};
    *desc_record(904,true)=(DescRecord){.set=904,.cb3={902,64,12},.cb4={902,128,64},.palette=905};
    float vp[16];
    mat4_identity(vp);
    memcpy(bytes+128,vp,64);
    VkCommandBuffer cmd=(void *)(uintptr_t)912;
    CmdBindState *st=get_cmd_state(cmd);
    PFN_vkCmdDrawIndexed draw=o_vkCmdDrawIndexed;
    PFN_vkCmdCopyBufferToImage copy=o_vkCmdCopyBufferToImage;
    o_vkCmdDrawIndexed=test_draw;
    o_vkCmdCopyBufferToImage=test_copy;
    for (int mode=0;mode<6;mode++) {
        next_frame(&rig,2,actor);
        unsigned bpp=mode&1?8:16;
        unsigned fmt=bpp==8?VK_FORMAT_R16G16B16A16_SFLOAT:VK_FORMAT_R32G32B32A32_SFLOAT;
        *st=(CmdBindState){.cmd=cmd,.recording=1,.active_rp=2,.bound_pipe=903,.sets={904},
            .bound_ib=902,.stride_bit=1ull<<16,.set_count=1,.snap=true,.actor_image=906,.body_memory=901,
            .body_start=256,.body_end=256+57*bpp,.injected_in_pass=mode>=2};
        memcpy(st->actor_vp,vp,64);
        memcpy(st->mount,actor->mount,sizeof st->mount);
        memcpy(st->mount_delta,actor->mount_delta,sizeof st->mount_delta);
        unsigned hand=mode==5?2:mode&1;
        float axial=mode==4?75.f:0;
        if (mode==3) {
            memcpy(st->mount[0],st->mount[1],12);
            st->mount[0][2]+=14;
            memcpy(st->mount_delta[0],st->mount_delta[1],12);
        }
        unsigned image=mode==1 || mode==2?907:906;
        *view_record(905,true)=(ViewRecord){905,image,fmt};
        Atlas *body=atlas_record(906,true);
        *body=(Atlas){.image=906,.width=128,.height=1,.format=fmt};
        VkBufferImageCopy region={.bufferOffset=256,.imageExtent={mode==0?128:57,1,1}};
        hk_vkCmdCopyBufferToImage(cmd,902,906,0,1,&region);
        st->actor_upload=body->upload_id;
        if (mode) {
            if (image!=906) *atlas_record(image,true)=(Atlas){.image=image,.width=128,.height=1,.format=fmt};
            region.bufferOffset=256+64*bpp;
            region.imageOffset.x=64;
            region.imageExtent.width=64;
            hk_vkCmdCopyBufferToImage(cmd,902,image,0,1,&region);
        }
        float cb[]={3.f/128,.5f,0};
        memcpy(bytes+64,cb,sizeof cb);
        const WeaponRig *r=weapon_rigs;
        assert(r->count==5 && r->blade);
        unsigned char *base=bytes+256+64*bpp;
        for (int j=0;j<15;j++) {
            int axis=j%3;
            float row[]={0,0,0,st->mount[hand][axis]+r->bb[axis]+(axis==0 && hand<2?3:axis==2?axial:0)};
            row[axis]=r->scale;
            if (bpp==16) memcpy(base+j*bpp,row,16);
            else for (unsigned k=0;k<4;k++) {
                _Float16 value=(_Float16)row[k];
                memcpy(base+j*bpp+k*2,&value,2);
            }
        }
        unsigned char before[4096];
        memcpy(before,bytes,sizeof bytes);
        unsigned saved=g_telemetry.weapon_remapped_draws_frame;
        ef.held_frame[0]=ef.held_frame[1]=0;
        SkinSource src;
        assert(skin_source(st,&src));
        capture_weapon(st,pipe_record(903,false),&src,24,0);
        assert(st->weapon_count==1);
        PendingWeapon p=st->weapons[0];
        st->weapon_count=0;
        bool injected=st->injected_in_pass;
        st->injected_in_pass=true;
        mr->coherent=false; snap_weapon(st,&p); mr->coherent=true;
        st->recording++; snap_weapon(st,&p); st->recording--;
        p.upload_id+=100; snap_weapon(st,&p); p.upload_id-=100;
        st->actor_vp[0]+=1; snap_weapon(st,&p); st->actor_vp[0]-=1;
        st->body_end+=10*bpp; snap_weapon(st,&p); st->body_end-=10*bpp;
        g_peer_count=1;
        memcpy(g_peer_pos[0],st->mount[hand],12);
        snap_weapon(st,&p);
        g_peer_count=0;
        assert(!memcmp(before,bytes,sizeof bytes) && saved==g_telemetry.weapon_remapped_draws_frame);
        st->injected_in_pass=injected;
        hk_vkCmdDrawIndexed(cmd,24,1,0,0,0);
        if (!injected) {
            assert(st->weapon_count==1 && !memcmp(before,bytes,sizeof bytes));
            st->injected_in_pass=true;
            flush_weapons(st);
        }
        assert(g_telemetry.weapon_remapped_draws_frame==saved+1);
        if (hand<2) assert(ef.held_frame[hand]==test_frame+1 && (ef.held_frame[1-hand]!=0)==(mode==3));
        else assert(!ef.held_frame[0] && !ef.held_frame[1]);
        assert(!memcmp(bytes,before,base-bytes));
        assert(!memcmp(base+15*bpp,before+(base-bytes)+15*bpp,sizeof bytes-(base-bytes)-15*bpp));
        Rig check={.scale=r->scale,.part=6};
        memcpy(check.bb_min,r->bb,12);
        for (unsigned j=0;j<5;j++) {
            float m[16];
            check.map[0]=j;
            assert(read_bone(&src,&check,0,m));
            for (int k=0;k<3;k++)
                assert(fabsf(m[12+k]-st->mount[hand][k]-st->mount_delta[hand][k]-(k==2?axial:0))<(bpp==16?.001f:.15f));
        }
        memcpy(before,bytes,sizeof bytes);
        if (mode==2) {
            /* A different image fed by the same staged bytes must not
             * apply a second correction. */
            *atlas_record(908,true)=(Atlas){.image=908,.width=128,.height=1,.format=fmt};
            hk_vkCmdCopyBufferToImage(cmd,902,908,0,1,&region);
            view_record(905,false)->image=908;
        }
        hk_vkCmdDrawIndexed(cmd,24,1,0,0,0);
        assert(!memcmp(before,bytes,sizeof bytes) && g_telemetry.weapon_remapped_draws_frame==saved+1);
        next_frame(&rig,2,actor);
        if (hand<2) assert(ef.grip[hand]>.5f);
    }
    assert(forwarded==12);
    o_vkCmdDrawIndexed=draw;
    o_vkCmdCopyBufferToImage=copy;
    mr->ptr=NULL;
    for (int i=0;i<50;i++) next_frame(&rig,2,actor);
    puts("PASS w00/001 FP16/FP32 before/after body, separate images and regions, both hands, back, 75 cm axial offset, duplicate/peer/alias/stale guards");
}

static void check_longsword(GilbertaGpuBoneUbo rig) {
    /* First restart strip from the w07/002 blade, not the separate saya. */
    const uint16_t ids[]={0,1,2,3,4,5,6,7,8,7,9,5,10,3,11,1,11,0,10,8,9,65535,4,6,12,13,
                          14,15,16,15,17,13,18,6,19,8,19,0,19,2,18,20,17,21,16,21,14,20,12,2,4};
    unsigned count=ARRAY_LEN(ids);
    for (unsigned i=0;i<ARRAY_LEN(weapon_strips);i++) if (weapon_strips[i].count==count) {
        weapon_start[count]=i+1;
        break;
    }
    unsigned char bytes[2048]={0};
    memcpy(bytes,ids,sizeof ids);
    MemoryRecord *mr=memory_record(921,true);
    *mr=(MemoryRecord){921,sizeof bytes,0,sizeof bytes,bytes,true};
    *buffer_record(922,true)=(BufferRecord){922,921,0,sizeof bytes};
    unsigned fmt=VK_FORMAT_R32G32B32A32_SFLOAT;
    *view_record(923,true)=(ViewRecord){923,924,fmt};
    VkCommandBuffer cmd=(void *)(uintptr_t)925;
    PipelineMeta meta={.stride=24};
    float vp[16];
    mat4_identity(vp);
    /* Fold the elbows over the knees. Source hands span 42 cm along
     * the grip with 14.3 cm lateral separation; Endfield FK gives a
     * different palm gap even with identical captured hand rotations. */
    for (int hand=0;hand<2;hand++) {
        float sign=hand?1:-1;
        int arm=hand?GILB_BONE_UPPERARM_L:GILB_BONE_UPPERARM_R;
        float *a=rig.bones[arm],*b=rig.bones[arm+1],*w=rig.bones[arm+2];
        a[0]=a[5]=0; a[1]=-sign; a[4]=sign;
        EfVec dir=ef_unit((EfVec){-10*sign,hand?-4:-22,hand?24:10},(EfVec){0,0,1});
        ef_arm_swing(b,(EfVec){sign,0,0},dir);
        w[12]=sign*(6.5f-70);
        w[13]=sign*3-37;
        w[14]=sign*21+2;
    }
    float initial=0,peak=0,scale_error=0;
    for (unsigned frame=0;frame<10;frame++) {
        CmdBindState st={.cmd=cmd,.recording=1,.active_rp=2,.injected_in_pass=true,.bound_ib=922,
            .actor_image=924,.body_memory=921,.body_start=256,.body_end=256+57*16,.actor_upload=frame+1};
        memcpy(st.actor_vp,vp,64);
        next_frame(&rig,2,&st);
        EfVec palms[2];
        for (int h=0;h<2;h++) {
            palms[h]=ef_add(ef_vec(st.mount[h]),ef_vec(st.mount_delta[h]));
            int arm=h?GILB_BONE_UPPERARM_L:GILB_BONE_UPPERARM_R;
            for (int k=arm;k<=arm+2;k++) {
                scale_error=fmaxf(scale_error,check_basis(ef_joint(k),1));
                if (k>arm) {
                    float length=sqrtf(distance2(ef_joint(k)+12,ef_joint(k-1)+12));
                    assert(fabsf(length-sqrtf(distance2(ef.rest[ef.canonical[k]]+12,
                                                      ef.rest[ef.canonical[k-1]]+12)))<.001f);
                }
            }
        }
        if (!frame) {
            initial=hypotf(palms[0].x-palms[1].x,palms[0].y-palms[1].y);
            assert(initial>12);
        }
        Atlas *a=atlas_record(924,true);
        *a=(Atlas){.image=924,.width=96,.height=1,.w=96,.h=1,.format=fmt,.src=922,
                   .pitch=96*16,.offset=256,.cmd=cmd,.frame=test_frame,.recording=1,.upload_id=frame+1};
        SkinSource src={a,vp,923,64,0};
        if (!frame) {
            capture_weapon(&st,&meta,NULL,count,0);
            assert(!st.weapon_count && !strcmp(g_telemetry.weapon_reject,"source"));
            a->frame--;
            capture_weapon(&st,&meta,&src,count,0);
            assert(!st.weapon_count && !strcmp(g_telemetry.weapon_reject,"recording"));
            a->frame++;
        }
        capture_weapon(&st,&meta,&src,count,0);
        assert(st.weapon_count==1);
        const WeaponRig *r=weapon_rigs+weapon_strips[st.weapons[0].strip].rig;
        assert(r->blade && !r->sheath && r->count==3 && fabsf(r->scale-322.15564f)<.001f);
        for (int j=0;j<9;j++) {
            float row[]={0,0,0,r->bb[j%3]+(j%3==2?65:0)};
            row[j%3]=r->scale;
            memcpy(bytes+256+(64+j)*16,row,16);
        }
        unsigned saved=g_telemetry.weapon_remapped_draws_frame;
        flush_weapons(&st);
        assert(st.snapped_count==1 && g_telemetry.weapon_remapped_draws_frame==saved+1);
        assert(ef.held_frame[0]==test_frame+1 && ef.held_frame[1]==test_frame+1);
        assert(ef_fk(&rig,3,&st,NULL) && !memcmp(ef.palette.map+2*EF_PALETTE_SIZE,
                                          ef.palette.map+3*EF_PALETTE_SIZE,ef.h.skin_bone_count*64));
        Rig check={.scale=r->scale,.part=6};
        memcpy(check.bb_min,r->bb,12);
        float m[16];
        assert(read_bone(&src,&check,0,m));
        if (frame) for (int h=0;h<2;h++) {
            peak=fmaxf(peak,hypotf(palms[h].x-m[12],palms[h].y-m[13]));
            assert(palms[h].z<m[14] && palms[h].z>m[14]-72);
        }
    }
    printf("w07/002 dual grip: initial gap %.4f cm, solved radial error %.7f cm, grip %.5f/%.5f, norm error %.8f\n",
           initial,peak,ef.grip[0],ef.grip[1],scale_error);
    assert(peak<.001f && scale_error<.00001f && ef.grip[0]>.99f && ef.grip[1]>.99f);
    mr->ptr=NULL;
}

static void check_channels(void) {
    EfFace *f=&ef.face;
    g_params.expressions_enabled=true;
    g_params.auto_blink_enabled=false;
    g_params.expression_intensity=0;
    for (unsigned i=0;i<EF_KEYS;i++) {
        memset(f->pose,0,sizeof f->pose);
        f->pose[i]=1;
        ef_expressions(1.f/60,6);
        assert(g_telemetry.active_shapekeys==1 && f->weights[i]>.8f);
        const GpkShapeKeyHeader *key=f->keys+i;
        assert(key->delta_count);
        for (unsigned j=0;j<key->delta_count;j++) {
            const GpkMorphDelta *delta=f->deltas+key->delta_offset+j;
            unsigned v=delta->vertex_index;
            for (unsigned k=0;k<3;k++) {
                float expected=f->base[v].pos[k]+delta->dpos[k]*f->weights[i];
                assert(fabsf(f->work[v].pos[k]-expected)<.00001f);
            }
        }
    }
    g_params.expression_intensity=1;
    static const unsigned active[]={2,6,6,6,4,7};
    for (int preset=0;preset<EF_PRESETS;preset++) {
        g_params.expression_preset=preset;
        for (int j=0;j<30;j++) ef_expressions(1.f/30,6);
        assert(g_telemetry.active_shapekeys==active[preset]);
    }
    g_params.expression_preset=4;
    g_params.auto_blink_enabled=true;
    for (int j=0;j<30;j++) ef_expressions(1.f/30,6);
    f->blink_clock=f->blink_period;
    for (int j=0;j<19;j++) {
        ef_expressions(.01f,6);
        assert(f->weights[16]>=.95f && f->weights[16]<=1);
        if (j==6) assert(f->weights[0]>.999f);
    }
    assert(!f->weights[0] && f->blink_period>=3.2f && f->blink_period<=5.2f);
    g_params.expressions_enabled=false;
    for (int j=0;j<30;j++) ef_expressions(1.f/30,6);
    assert(!f->active);
    puts("PASS all 52 channels, 17156 sparse deltas, six presets and Wink blink envelope");
}

static void check_expression(unsigned sample,const GilbertaGpuBoneUbo *rig,CmdBindState *actor) {
    EfFace *f=&ef.face;
    unsigned slot=sample+1;
    size_t bytes=f->count*sizeof(GpkVertex);
    if (!sample) {
        assert(ef.h.shapekey_count==52 && ef.h.morph_delta_count==17156);
        printf("morph range [%u,%u], compact %u vertices (%zu bytes)\n",f->vmin,f->vmax,f->count,bytes);
        assert(f->count==3350 && !f->active);
        return;
    }
    g_params.expressions_enabled=sample!=4;
    g_params.auto_blink_enabled=sample==3;
    g_params.expression_intensity=sample==3?0:1;
    g_params.expression_preset=sample==1?4:3;
    for (int i=0;i<30;i++) next_frame(rig,slot,actor);
    if (sample==4) {
        assert(!f->active && !g_telemetry.active_shapekeys && !memcmp(f->work,f->base,bytes));
        return;
    }
    if (sample==1) {
        assert(f->weights[16]==.95f && !f->weights[0] && f->weights[9]==.60f && f->weights[23]==.40f);
        assert(g_telemetry.active_shapekeys==4);
    } else if (sample==2) {
        assert(f->weights[6]==.70f && f->weights[22]==.70f && f->weights[32]==.35f && f->weights[51]==.55f);
        assert(g_telemetry.active_shapekeys==6);
    } else {
        /* A 30 Hz sample can miss the 70 ms closure peak. Sample the
         * randomized cycle at 120 Hz to capture a nearly closed frame. */
        for (int i=0;i<640 && f->weights[0]<.95f;i++) ef_expressions(1.f/120,slot);
        assert(f->weights[0]>.95f && f->weights[0]==f->weights[16] && g_telemetry.active_shapekeys==2);
    }
    float saved[EF_KEYS];
    memcpy(saved,f->weights,sizeof saved);
    assert(ef_fk(rig,slot,actor,NULL) && !memcmp(saved,f->weights,sizeof saved));
    assert(f->active && f->slot==slot && !memcmp(f->vb.map+slot*bytes,f->work,bytes));
    float motion=0;
    for (unsigned i=0;i<f->count;i++)
        motion=fmaxf(motion,sqrtf(distance2(f->base[i].pos,f->work[i].pos)));
    printf("sample %u active %u max vertex displacement %.5f cm\n",sample,g_telemetry.active_shapekeys,motion);
    assert(motion>.01f);
}

static void mat4_post_rot_x(float m[16], float angle_rad) {
    float c = cosf(angle_rad), s = sinf(angle_rad);
    for (int row = 0; row < 3; ++row) {
        float y = m[4 + row];
        float z = m[8 + row];
        m[4 + row] = y * c + z * s;
        m[8 + row] = -y * s + z * c;
    }
}

static void check_native_ctc(GilbertaGpuBoneUbo *rig,CmdBindState *actor) {
    const Rig *r=&k_native_ctc_rig;
    g_params.physics_enabled=g_params.physics_use_native_ctc=true;
    unsigned char bytes[16384]={0};
    MemoryRecord *mr=memory_record(931,true);
    *mr=(MemoryRecord){931,sizeof bytes,0,sizeof bytes,bytes,true};
    *buffer_record(932,true)=(BufferRecord){932,931,0,sizeof bytes};
    for (unsigned bpp=8;bpp<=16;bpp+=8) {
        Atlas a={.src=932,.w=1024,.h=1,.pitch=1024*bpp,
            .format=bpp==16?VK_FORMAT_R32G32B32A32_SFLOAT:VK_FORMAT_R16G16B16A16_SFLOAT};
        SkinSource src={.atlas=&a,.x=5};
        for (unsigned j=0;j<3*NATIVE_CTC_BONE_COUNT;j++) {
            unsigned axis=j%3;
            float row[4]={0,0,0,r->bb_min[axis]};
            row[axis]=r->scale;
            uint8_t *dest=bytes+(src.x+j)*bpp;
            if (bpp==16) memcpy(dest,row,16);
            else for (unsigned k=0;k<4;k++) {
                _Float16 v=(_Float16)row[k];
                memcpy(dest+2*k,&v,2);
            }
        }
        NativeCtcPose ctc={0};
        LARGE_INTEGER begin,end;
        QueryPerformanceCounter(&begin);
        for (int n=0;n<20000;n++) {
            capture_native_ctc_pose(&src,r,&ctc);
            assert(ctc.count==108);
        }
        QueryPerformanceCounter(&end);
        printf("CTC FP%u capture: %.3f us/pose\n",2*bpp,
               (end.QuadPart-begin.QuadPart)*1e6/g_qpc_freq.QuadPart/20000);
        for (unsigned k=0;k<ctc.count;k++) {
            unsigned i=k_native_ctc_links[k].gpk_bone;
            assert(i<ef.h.bone_count && (!k || i>k_native_ctc_links[k-1].gpk_bone));
            assert(fabsf(ctc.rot[k][0]-1)<.001f);
            mat4_post_rot_x(ctc.rot[k],.25f);
        }
        ++test_frame;
        assert(ef_fk(rig,3,actor,&ctc) && !ef.dynamics.initialized);
        assert(g_telemetry.native_ctc_bones_active==108);
        for (unsigned k=0;k<ctc.count;k++) {
            unsigned i=k_native_ctc_links[k].gpk_bone;
            float expected[16];
            ef_mul(expected,ctc.rot[k],ef.rest[i]);
            for (int j=0;j<12;j++) assert(fabsf(expected[j]-ef.world[i][j])<.001f);
        }
        a.w=src.x+3*NATIVE_CTC_BONE_COUNT-1;
        capture_native_ctc_pose(&src,r,&ctc);
        assert(!ctc.count);
        a.w=1024;
        memset(bytes+(src.x+3*r->map[k_native_ctc_links[27].native_gid])*bpp,0,3*bpp);
        capture_native_ctc_pose(&src,r,&ctc);
        assert(!ctc.count);
        ++test_frame;
        assert(ef_fk(rig,3,actor,&ctc) && ef.dynamics.initialized);
        assert(!g_telemetry.native_ctc_bones_active);
    }
    mr->ptr=NULL;
    puts("PASS native CTC 108 rotations, truncated and corrupt palettes, XPBD fallback");
}

static void check_gu_lighting(void) {
    assert(g_params.gu_lighting && g_params.auto_scene_light_weight==1.f);
    float cb[112]={0},*camera=cb,*light=cb+20,*ambient=cb+32;
    camera[18]=300;
    light[5]=1;
    light[8]=1.12f;light[9]=1;light[10]=.85f;light[11]=.75f;
    ambient[11]=.55f;ambient[15]=.59f;ambient[19]=.62f;
    ambient[9]=.1f;ambient[20]=-.08f;
    MemoryRecord *mr=memory_record(981,true);
    *mr=(MemoryRecord){981,sizeof cb,0,sizeof cb,(uint8_t *)cb,true};
    *buffer_record(982,true)=(BufferRecord){982,981,0,sizeof cb};
    DescRecord fs={.cb5={982,0,80},.cb8={982,80,48},.cb9={982,128,144}};
    EfMapLight map;
    GilbertaGpuSceneUbo scene={0};
    assert(ef_map_light(&fs,camera+16,&map) && map.have_sh);
    ef_map_colors(&map,&scene);
    assert(scene.gu_params[1]==1 && scene.gu_sh[3][0]==-.08f && scene.scene_key_color[1]==.75f);
    ambient[20]=NAN;
    assert(ef_map_light(&fs,camera+16,&map) && !map.have_sh);
    light[5]=0;
    assert(!ef_map_light(&fs,camera+16,&map));
    mr->ptr=NULL;
    FrameWindow w={.mode=-1};
    LARGE_INTEGER now={0};
    for (int mode=0;mode<2;mode++) {
        for (int i=0;i<=180;i++) {
            now.QuadPart+=g_qpc_freq.QuadPart/(mode?144:60);
            measure_frame(&w,now,mode);
        }
        assert(fabsf(g_telemetry.frame_ms[mode]-1000.f/(mode?144:60))<.01f);
        assert(fabsf(g_telemetry.frame_ms[mode]-g_telemetry.frame_p95_ms[mode])<.01f);
    }
    puts("PASS GU sun, SH, malformed inputs and separate timing windows");
}

/* Optional output of WalkDrink/test_native_dash.py --out. Upper-body changes
 * must not alter either foot or the source sprint's pelvis translation. */
static void check_dash_fk(GilbertaGpuBoneUbo rig,CmdBindState *actor) {
    const char *path=getenv("EF2_DASH_FILE");
    if (!path) return;
    FILE *f=fopen(path,"rb");
    assert(f);
    NativeCtcPose ctc={.count=NATIVE_CTC_LINK_COUNT};
    for (unsigned k=0;k<ctc.count;k++) mat4_identity(ctc.rot[k]);
    float min_gap=0,max_gap=0;
    for (int frame=0;frame<40;frame++) {
        float tracks[8][4];
        assert(fread(tracks,sizeof tracks,1,f)==1);
        GpkBone b={0};
        memcpy(b.local_rot,tracks[0],16);
        memcpy(b.local_pos,tracks[1],12);
        ef_local(rig.bones[0],&b);
        memcpy(rig.bones[1],rig.bones[0],64);
        memset(b.local_pos,0,12);
        for (int side=0;side<2;side++) {
            int first=side?GILB_BONE_THIGH_R:GILB_BONE_THIGH_L;
            for (int i=0;i<3;i++) {
                float local[16];
                memcpy(b.local_rot,tracks[2+3*side+i],16);
                ef_local(local,&b);
                ef_mul(rig.bones[first+i],rig.bones[i?first+i-1:1],local);
            }
            memcpy(rig.bones[first+3],rig.bones[first+2],64);
        }
        ++test_frame;
        assert(ef_fk(&rig,3,actor,&ctc));
        float legs[8][16];
        for (int j=0;j<8;j++) memcpy(legs[j],ef_joint(GILB_BONE_THIGH_L+j),64);
        GilbertaGpuBoneUbo drink=rig;
        mat4_post_rot_x(drink.bones[GILB_BONE_SPINE1],-.35f);
        mat4_post_rot_x(drink.bones[GILB_BONE_FOREARM_R],1.1f);
        ++test_frame;
        assert(ef_fk(&drink,4,actor,&ctc) && !ef.dynamics.initialized);
        for (int j=0;j<8;j++) assert(!memcmp(legs[j],ef_joint(GILB_BONE_THIGH_L+j),64));
        assert(distance2(ef_joint(GILB_BONE_PELVIS)+12,tracks[1])<.001f);
        float gap=legs[2][14]-legs[6][14];
        min_gap=fminf(min_gap,gap);
        max_gap=fmaxf(max_gap,gap);
    }
    assert(fgetc(f)==EOF && min_gap< -20 && max_gap>20);
    fclose(f);
    printf("PASS GU sprint FK with native CTC, 40 phases, ankle separation %.2f..%.2f cm\n",min_gap,max_gap);
}

int main(void) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX|SEM_FAILCRITICALERRORS);
    setbuf(stdout,NULL);
    InitializeCriticalSection(&g_lock);
    HMODULE vk=LoadLibraryA("vulkan-1.dll");
    assert(vk && LoadLibraryW(L"D:\\Games\\V0.20.0\\runtime\\libshaderc_shared.dll"));
    LOAD(vkCreateInstance); LOAD(vkEnumeratePhysicalDevices); LOAD(vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(vkCreateDevice); LOAD(vkGetDeviceQueue); LOAD(vkCreateCommandPool); LOAD(vkAllocateCommandBuffers);
    LOAD(vkBeginCommandBuffer); LOAD(vkEndCommandBuffer); LOAD(vkQueueSubmit); LOAD(vkDeviceWaitIdle);
    LOAD(vkCreateRenderPass); LOAD(vkCreateFramebuffer); LOAD(vkGetImageMemoryRequirements); LOAD(vkBindImageMemory);
    LOAD(vkCmdBeginRenderPass); LOAD(vkCmdEndRenderPass); LOAD(vkCmdSetViewport); LOAD(vkCmdSetScissor);
    LOAD(vkCmdCopyImageToBuffer); LOAD(vkCmdPipelineBarrier); LOAD(vkDestroyRenderPass); LOAD(vkDestroyFramebuffer);
    LOAD(vkDestroyDevice); LOAD(vkDestroyInstance); LOAD(vkDestroyCommandPool);
    SET(p_,vkGetPhysicalDeviceMemoryProperties); SET(p_,vkCreateBuffer); SET(p_,vkGetBufferMemoryRequirements);
    SET(p_,vkAllocateMemory); SET(p_,vkCreateShaderModule); SET(p_,vkCreateDescriptorSetLayout);
    SET(p_,vkCreatePipelineLayout); SET(p_,vkCreateDescriptorPool); SET(p_,vkAllocateDescriptorSets);
    SET(p_,vkDestroyPipeline); SET(p_,vkDestroyPipelineLayout); SET(p_,vkDestroyBuffer); SET(p_,vkFreeMemory);
    SET(p_,vkDestroyDescriptorSetLayout); SET(p_,vkDestroyDescriptorPool); SET(p_,vkDestroyShaderModule);
    SET(o_,vkBindBufferMemory); SET(o_,vkMapMemory); SET(o_,vkUnmapMemory); SET(o_,vkUpdateDescriptorSets);
    SET(o_,vkCreateImage); SET(o_,vkDestroyImage); SET(o_,vkCreateImageView); SET(o_,vkDestroyImageView);
    SET(o_,vkCreateGraphicsPipelines); SET(o_,vkCmdCopyBufferToImage); SET(o_,vkQueueSubmit);
    SET(o_,vkCmdBindVertexBuffers); SET(o_,vkCmdBindIndexBuffer); SET(o_,vkCmdBindDescriptorSets);
    SET(o_,vkCmdBindPipeline); SET(o_,vkCmdDrawIndexed);
    VkInstance instance;
    VkInstanceCreateInfo ici={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    const char *layer="VK_LAYER_KHRONOS_validation",*ext=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkValidationFeatureEnableEXT sync=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validation={.sType=VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
        .enabledValidationFeatureCount=1,.pEnabledValidationFeatures=&sync};
    if (getenv("EF2_VALIDATE")) {
        ici.enabledLayerCount=ici.enabledExtensionCount=1;
        ici.ppEnabledLayerNames=&layer; ici.ppEnabledExtensionNames=&ext; ici.pNext=&validation;
    }
    OK(vkCreateInstance(&ici,NULL,&instance));
    LOAD(vkGetInstanceProcAddr);
    VkDebugUtilsMessengerEXT messenger=0;
    if (ici.enabledLayerCount) {
        PFN_vkCreateDebugUtilsMessengerEXT create=(void *)vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT debug={.sType=VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT,
            .pfnUserCallback=report_validation};
        assert(create);
        OK(create(instance,&debug,NULL,&messenger));
    }
    uint32_t n=8;
    VkPhysicalDevice devices[8];
    OK(vkEnumeratePhysicalDevices(instance,&n,devices));
    assert(n);
    g_phys_dev=devices[0];
    VkQueueFamilyProperties props[64]; n=64;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys_dev,&n,props);
    unsigned family=0;
    while (family<n && !(props[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)) family++;
    assert(family<n);
    float priority=1;
    VkDeviceQueueCreateInfo qi={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,NULL,0,family,1,&priority};
    VkPhysicalDeviceFeatures features={.textureCompressionBC=VK_TRUE};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,
        .pQueueCreateInfos=&qi,.pEnabledFeatures=&features};
    OK(vkCreateDevice(g_phys_dev,&di,NULL,&g_device));
    VkQueue queue;
    vkGetDeviceQueue(g_device,family,0,&queue);
    void *ctx[]={instance,g_phys_dev,g_device};
    g_host_g_vk=(uint8_t *)ctx;
    g_pending_seq=pending;
    g_host_frame_ct=frame_counter;
    QueryPerformanceFrequency(&g_qpc_freq);
    gilberta_fe_init_defaults(&g_params);
    g_params.expressions_enabled=g_params.physics_enabled=false;
    assert(ensure_gpu_resources());
    ef_load();
    puts(g_telemetry.status_text);
    assert(ef.prepared);
    check_gu_lighting();
    if (getenv("EF2_STUDIO")) g_params.gu_lighting=false;
    FILE *file=fopen("gilberta_ef2.gpk","rb");
    assert(file);
    fseek(file,0,SEEK_END);
    size_t size=ftell(file);
    uint8_t *raw=malloc(size);
    rewind(file);
    assert(raw && fread(raw,1,size,file)==size);fclose(file);
    assert(!ef_validate(raw,95) && !ef_validate(raw,size-1));
    GpkHeader *h=(void *)raw;
    uint32_t *idx=(void *)(raw+h->indices_offset);
    assert(ef.index_type==VK_INDEX_TYPE_UINT16);
    const uint16_t *compact=(const uint16_t *)(ef.staging.map+ef.mesh_copy[1].srcOffset);
    for (unsigned i=0;i<h->index_count;i++) assert(idx[i]==compact[i]);
    puts("PASS every GPK index round-trips, 16-bit upload");
    uint32_t orig=*idx; *idx=UINT32_MAX; assert(!ef_validate(raw,size)); *idx=orig;
    GpkMaterial *mat0=(void *)(raw+h->materials_offset);
    int32_t tex=mat0->tex_indices[0];mat0->tex_indices[0]=INT32_MAX;
    assert(!ef_validate(raw,size));mat0->tex_indices[0]=tex;
    GpkBone *bone=(void *)(raw+h->bones_offset);
    bone->parent_index=1;assert(!ef_validate(raw,size));bone->parent_index=-1;
    GpkChainNode *node=(void *)(raw+h->chain_nodes_offset);
    node->parent_node=0;assert(!ef_validate(raw,size));node->parent_node=-1;
    GpkCollider *col=(void *)(raw+h->colliders_offset);
    uint16_t saved=col->bone_index;
    col->bone_index=h->bone_count;assert(!ef_validate(raw,size));col->bone_index=saved;
    GpkShapeKeyHeader *key=(void *)(raw+h->shapekeys_offset);
    uint32_t count=key->delta_count;
    key->delta_count=UINT32_MAX;assert(!ef_validate(raw,size));key->delta_count=count;
    GpkMorphDelta *delta=(void *)(raw+h->morph_deltas_offset);
    uint32_t vertex=delta->vertex_index;
    delta->vertex_index=h->vertex_count;assert(!ef_validate(raw,size));delta->vertex_index=vertex;
    assert(ef_validate(raw,size));free(raw);
    puts("PASS truncated GPK and invalid index, texture, parent, chain, collider, key and delta rejection");
    VkCommandPoolCreateInfo cpi={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,NULL,0,family};
    VkCommandPool cp;
    OK(vkCreateCommandPool(g_device,&cpi,NULL,&cp));
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo cai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,NULL,cp,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
    OK(vkAllocateCommandBuffers(g_device,&cai,&cmd));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    OK(vkBeginCommandBuffer(cmd,&begin));
    ef_record_upload(cmd);
    enum { W=512,H=512 };
    VkImageView views[2]; VkImage images[2]; VkDeviceMemory mem[2];
    VkAttachmentDescription att[2]={0};
    for (unsigned i=0;i<2;i++) {
        VkFormat fmt=i?VK_FORMAT_D32_SFLOAT:VK_FORMAT_R8G8B8A8_UNORM;
        VkImageCreateInfo ci={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
            .format=fmt,.extent={W,H,1},.mipLevels=1,.arrayLayers=1,.samples=1,
            .usage=i?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
        OK(o_vkCreateImage(g_device,&ci,NULL,images+i));
        VkMemoryRequirements r; vkGetImageMemoryRequirements(g_device,images[i],&r);
        VkMemoryAllocateInfo mi={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,NULL,r.size,find_memory_type(r.memoryTypeBits,1)};
        OK(p_vkAllocateMemory(g_device,&mi,NULL,mem+i));
        OK(vkBindImageMemory(g_device,images[i],mem[i],0));
        VkImageViewCreateInfo vi={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=images[i],
            .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=fmt,.subresourceRange={i?2:1,0,1,0,1}};
        OK(o_vkCreateImageView(g_device,&vi,NULL,views+i));
        att[i]=(VkAttachmentDescription){.format=fmt,.samples=1,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp=VK_ATTACHMENT_STORE_OP_STORE,.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .finalLayout=i?VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    }
    VkAttachmentReference color={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depth={1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp={.pipelineBindPoint=0,.colorAttachmentCount=1,.pColorAttachments=&color,.pDepthStencilAttachment=&depth};
    VkSubpassDependency deps[]={
        {VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|
         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0}
    };
    VkRenderPassCreateInfo ri={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=2,.pAttachments=att,
        .subpassCount=1,.pSubpasses=&sp,.dependencyCount=2,.pDependencies=deps};
    VkRenderPass rp;
    OK(vkCreateRenderPass(g_device,&ri,NULL,&rp));
    PipelineMeta meta={.samples=1,.color_attachments=1,.depth_compare_op=VK_COMPARE_OP_LESS_OR_EQUAL};
    GilbertaPassPipeline *gp=get_or_create_pass_pipeline(rp,&meta,VK_FRONT_FACE_COUNTER_CLOCKWISE,1);
    assert(gp && !gp->ef2_failed);
    unsigned variants=0;
    for (int i=0;i<12;i++) variants+=gp->ef2[i]!=0;
    printf("pipelines=%u materials=%u descriptors=%u\n",variants,ef.h.material_count,ef.h.material_count*13+2);
    assert(variants==4);
    VkFramebufferCreateInfo fi={VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,NULL,0,rp,2,views,W,H,1};
    VkFramebuffer fb;
    OK(vkCreateFramebuffer(g_device,&fi,NULL,&fb));
    VkClearValue clear[2]={0};
    clear[1].depthStencil.depth=1;
    VkRenderPassBeginInfo rbi={VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{W,H}},2,clear};
    VkViewport vp={0,0,W,H,0,1};
    CmdBindState actor={0};
    GilbertaGpuBoneUbo rig={0};
    for (int i=0;i<27;i++) mat4_identity(rig.bones[i]);
    assert(ef_fk(&rig,1,&actor,NULL));
    const float *mat=(void *)(ef.palette.map+EF_PALETTE_SIZE);
    float err=0;
    for (unsigned i=0;i<ef.h.skin_bone_count;i++) {
        float bind[16];
        unsigned bone=ef.remap[i];
        ef_mul(bind,ef.rest[bone],ef.bones[bone].inv_bind);
        for (unsigned j=0;j<16;j++) {
            err=fmaxf(err,fabsf(bind[j]-(j%5==0)));
            if (!ef.finger[bone]) err=fmaxf(err,fabsf(mat[16*i+j]-(j%5==0)));
        }
    }
    printf("rest identity max error %.8f\n",err);
    assert(err<.005);
    GilbertaGpuBoneUbo pose=rig;
    for (unsigned i=0;i<27;i++) {
        pose.bones[i][12]=12;
        pose.bones[i][13]=-3;
        pose.bones[i][14]=24;
    }
    float *arm=pose.bones[GILB_BONE_UPPERARM_R];
    arm[0]=arm[5]=0;arm[1]=1;arm[4]=-1;
    assert(ef_fk(&pose,2,&actor,NULL));
    assert(distance2(ef_joint(GILB_BONE_PELVIS)+12,pose.bones[0]+12)<.0001f);
    for (unsigned j=0;j<ef.h.bone_count;j++) {
        int p=ef.bones[j].parent_index;
        if (p>=0) assert(fabsf(sqrtf(distance2(ef.rest[j]+12,ef.rest[p]+12))-
            sqrtf(distance2(ef.world[j]+12,ef.world[p]+12)))<.001f);
    }
    assert(ef_joint(GILB_BONE_FOREARM_R)[13]<ef_joint(GILB_BONE_UPPERARM_R)[13]-20);
    puts("PASS rotated upper arm, root translation and all FK lengths");
    assert(ef_fk(&rig,1,&actor,NULL));
    check_physics(rig,&actor);
    check_controls();
    check_contact();
    check_drape_sweep();
    check_stepped_pose(false);
    check_stepped_pose(true);
    check_rear_intrusion();
    check_rear_motion(rig,&actor);
    check_cart(rig,&actor);
    check_yoke_contact();
    check_run_stop(rig,&actor,false);
    check_run_stop(rig,&actor,true);
    check_preview(rig,&actor);
    check_coat(rig,&actor);
    for (int i=0;i<4;i++) check_idle(i&1,i>=2);
    check_fingers(rig,&actor);
    check_longsword(rig);
    for (int i=0;i<40;i++) next_frame(&rig,2,&actor);
    check_weapon(rig,&actor);
    check_channels();
    next_frame(&rig,1,&actor);
    GilbertaGpuSceneUbo scene={0};
    mat4_identity(scene.view_proj);
    scene.view_proj[0]=1.f/110;scene.view_proj[5]=-1.f/110;scene.view_proj[10]=-.003f;scene.view_proj[14]=.5f;
    scene.camera_pos[2]=300; scene.npr_params2[1]=193;scene.npr_params2[2]=1;
    gilberta_fe_fill_npr_uniforms(&g_params,0,ef_joint(GILB_BONE_HEAD),NULL,0,false,&scene);
    if (getenv("NO_OUTLINE")) g_params.outline_width=0;
    enum { SAMPLES=5, IMAGE_BYTES=W*H*4 };
    EfBuffer output={0};
    assert(ef_buffer(&output,SAMPLES*IMAGE_BYTES,VK_BUFFER_USAGE_TRANSFER_DST_BIT,NULL));
    for (unsigned i=0;i<SAMPLES;i++) {
        vkCmdBeginRenderPass(cmd,&rbi,0);
        vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&rbi.renderArea);
        check_expression(i,&rig,&actor);
        memcpy(g_scene_main_map+(i+1)*SCENE_STRIDE,&scene,sizeof scene);
        ef_draw(cmd,gp,i+1);
        vkCmdEndRenderPass(cmd);
        VkBufferImageCopy copy={.bufferOffset=i*IMAGE_BYTES,.imageSubresource={1,0,0,1},.imageExtent={W,H,1}};
        vkCmdCopyImageToBuffer(cmd,images[0],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output.buf,1,&copy);
    }
    VkMemoryBarrier mb={VK_STRUCTURE_TYPE_MEMORY_BARRIER,NULL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&mb,0,NULL,0,NULL);
    OK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    OK(vkQueueSubmit(queue,1,&submit,0));
    OK(vkDeviceWaitIdle(g_device));
    unsigned pixels=0;
    for (int i=0;i<W*H;i++) pixels+=output.map[i*4+3]!=0;
    printf("nonzero pixels=%u\n",pixels);
    assert(pixels>5000);
    for (unsigned i=1;i<SAMPLES;i++) {
        unsigned changed=0;
        for (int j=0;j<IMAGE_BYTES;j+=4) changed+=memcmp(output.map+j,output.map+i*IMAGE_BYTES+j,4)!=0;
        printf("sample %u: %u changed pixels\n",i,changed);
        assert(i==4?!changed:changed>0);
    }
    FILE *out=fopen("ef2-smoke.rgba","wb");assert(out);
    fwrite(output.map,4,W*H,out);fclose(out);
    ef_release_buffer(&output);
    vkDestroyCommandPool(g_device,cp,NULL);
    vkDestroyFramebuffer(g_device,fb,NULL);
    vkDestroyRenderPass(g_device,rp,NULL);
    for (unsigned i=0;i<2;i++) {
        o_vkDestroyImageView(g_device,views[i],NULL);o_vkDestroyImage(g_device,images[i],NULL);p_vkFreeMemory(g_device,mem[i],NULL);
        att[i].samples=VK_SAMPLE_COUNT_4_BIT;
    }
    OK(vkCreateRenderPass(g_device,&ri,NULL,&rp));
    meta.samples=4;
    gp=get_or_create_pass_pipeline(rp,&meta,VK_FRONT_FACE_CLOCKWISE,1);
    assert(gp && !gp->ef2_failed && gp->samples==4);
    vkDestroyRenderPass(g_device,rp,NULL);
    check_native_ctc(&rig,&actor);
    check_dash_fk(rig,&actor);
    release_gpu_resources();
    vkDestroyDevice(ctx[2],NULL);
    if (messenger) {
        PFN_vkDestroyDebugUtilsMessengerEXT destroy=(void *)vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT");
        destroy(instance,messenger,NULL);
        printf("Khronos validation including synchronization: %u errors\n",validation_errors);
        if (validation_errors) return 1;
    }
    vkDestroyInstance(instance,NULL);
    puts("PASS EF2 Vulkan upload, FK, draw/readback, 1x+4x pipelines");
    return 0;
}

