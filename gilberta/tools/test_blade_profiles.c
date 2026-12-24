/* CPU-only integration test. Substitute mapped upload memory and Vulkan draw
 * sinks, exercising the real snap, deferred pass and geometry paths.
 * Build with the flags and objects from build_gilberta.ps1, replacing
 * gilberta_backend.o with this source and omitting -shared. */
#include "../backend/gilberta_backend.c"
#include "valor_ls_shaders.h"
#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr,"[FAIL] line %d: %s\n", __LINE__, #test); exit(1); \
} } while (0)

static uint64_t frame = 100;
static uint64_t host_frame(void) { return frame; }
static ValorVfxVertex vb[VALOR_VFX_MAX_VERTS];
static uint32_t ib[VALOR_VFX_MAX_INDICES], indices;
static uint8_t ubo[sizeof(ValorVfxSceneUbo)];

static void bind_vertices(VkCommandBuffer c,uint32_t a,uint32_t b,const VkBuffer *v,const VkDeviceSize *o) {
    (void)c;(void)a;(void)b;(void)v;(void)o;
}
static void bind_indices(VkCommandBuffer c,VkBuffer b,VkDeviceSize o,VkIndexType t) {
    (void)c;(void)b;(void)o;(void)t;
}
static void bind_sets(VkCommandBuffer c,VkPipelineBindPoint p,VkPipelineLayout l,uint32_t a,uint32_t n,
                      const VkDescriptorSet *sets,uint32_t m,const uint32_t *off) {
    (void)c;(void)p;(void)l;(void)a;(void)n;(void)sets;(void)m;(void)off;
}
static void bind_pipeline(VkCommandBuffer c,VkPipelineBindPoint p,VkPipeline v) {
    (void)c;(void)p;(void)v;
}
static void draw_indices(VkCommandBuffer c,uint32_t n,uint32_t instances,uint32_t first,int32_t base,uint32_t id) {
    (void)c;(void)instances;(void)base;(void)id;
    CHECK(first==indices);
    indices+=n;
}
static void flush_test(CmdBindState *st) {
    st->valor_weapon_pending=true;
    indices=0;
    g_valor_vfx.ring_slot=0;
    flush_valor_vfx_in_pass(st->cmd,st);
    for (unsigned i=0;i<indices;i++) CHECK(ib[i]<g_valor_vfx.last_vert_count);
}
static void check_aura(const ValorLsRuntime *rt) {
    unsigned n=rt->weapon_curve_count;
    CHECK(g_valor_vfx.last_vert_count==4*n && indices==12*(n-1));
    for (unsigned i=0;i<n;i++) {
        float dot=0;
        for (int j=0;j<2;j++) {
            const ValorVfxVertex *a=vb+2*(i+j*n), *b=a+1;
            CHECK(a->params[0]==VALOR_EFX_BLADE_AURA && a->uv[0]==0 && b->uv[0]==1);
            CHECK(a->uv[1]==b->uv[1] && (i ? a->uv[1]>(a-2)->uv[1] : a->uv[1]==0));
            if (i==n-1) CHECK(a->uv[1]==1);
            CHECK(fabsf(distance2(a->pos,b->pos)-169)<.005f);
            for (int k=0;k<3;k++) CHECK(fabsf((a->pos[k]+b->pos[k])*.5f-rt->weapon_curve[i][k])<.001f);
        }
        for (int k=0;k<3;k++) dot+=vb[2*i].normal[k]*vb[2*(n+i)].normal[k];
        CHECK(fabsf(dot)<.001f);
    }
}

int main(void) {
    InitializeCriticalSection(&g_lock);
    g_host_frame_ct=host_frame;
    valor_ls_params_init_defaults(&g_valor_params);
    g_valor_vfx=(ValorVfxContext){.initialized=true,.vb_map=vb,.ib_map=ib,.ubo_map=ubo,
        .vk={.vkCmdBindVertexBuffers=bind_vertices,.vkCmdBindIndexBuffer=bind_indices,
             .vkCmdBindDescriptorSets=bind_sets,.vkCmdBindPipeline=bind_pipeline,.vkCmdDrawIndexed=draw_indices}};
    ValorLsRuntime *rt=&g_valor_rt;
    rt->blade_aura_alpha=1;
    rt->last_dt=.016f;
    CmdBindState st={.cmd=(VkCommandBuffer)1,.active_rp=1,.recording=1,.snap=true,.injected_in_pass=true,
        .actor_image=1,.actor_upload=1,.valor_pipes={.alpha_pipe=1,.add_pipe=2},
        .mount={{0},{200},{200}},.mount_delta={{2,3,4}}};
    float rows[16][3][4]={0};
    *buffer_record(1,true)=(BufferRecord){.buffer=1,.memory=1,.size=sizeof(rows)};
    *memory_record(1,true)=(MemoryRecord){.memory=1,.size=sizeof(rows),.ptr=(const uint8_t*)rows,.coherent=true};
    *view_record(1,true)=(ViewRecord){.view=1,.image=1,.format=VK_FORMAT_R32G32B32A32_SFLOAT};
    Atlas *a=atlas_record(1,true);
    *a=(Atlas){.image=1,.cmd=st.cmd,.src=1,.w=48,.h=1,.pitch=sizeof(rows),
               .format=VK_FORMAT_R32G32B32A32_SFLOAT,.recording=1,.upload_id=1};
    PendingWeapon p={.image=1,.view=1,.upload_id=1};
    unsigned tested=0;
    for (unsigned i=0;i<ARRAY_LEN(weapon_rigs);i++) {
        const WeaponBladeProfile *profile=weapon_blade_profiles+i;
        if (!profile->count) continue;
        CHECK(profile->count<=VALOR_BLADE_CURVE_MAX);
        const WeaponRig *r=weapon_rigs+i;
        CHECK(r->blade && !r->sheath && r->count<=16);
        a->frame=++frame;
        st.snapped_count=0;
        for (int b=0;b<r->count;b++) for (int k=0;k<3;k++) {
            rows[b][k][k]=r->scale;
            rows[b][k][3]=r->bb[k]+b*10;
        }
        for (unsigned j=0;j<ARRAY_LEN(weapon_strips) && !st.snapped_count;j++) {
            if (weapon_strips[j].rig!=i) continue;
            p.strip=j;
            while (p.strip && !memcmp(weapon_strips+p.strip,weapon_strips+p.strip-1,offsetof(WeaponStrip,rig)))
                p.strip--;
            snap_weapon(&st,&p);
        }
        CHECK(st.snapped_count==1 && rt->weapon_curve_count==profile->count && rt->weapon_live_valid);
        for (unsigned j=0;j<profile->count;j++) {
            const WeaponBladePoint *bp=weapon_blade_points+profile->first+j;
            unsigned sum=0;
            float shift=0;
            for (int k=0;k<4;k++) {
                CHECK(bp->bone[k]<r->count);
                sum+=bp->weight[k];
                shift+=bp->bone[k]*10*bp->weight[k]/255.f;
            }
            CHECK(sum==255);
            for (int k=0;k<3;k++) {
                float diff=rt->weapon_curve[j][k]-bp->pos[k]-shift-(k+2);
                if (fabsf(diff)>=.1f) fprintf(stderr,"rig %u point %u [%d] diff %f, strip %u\n",i,j,k,diff,p.strip);
                CHECK(fabsf(diff)<.1f);
            }
        }
        flush_test(&st);
        check_aura(rt);
        tested++;
    }
    CHECK(tested==105);
    /* Rotate bone 3 about the real pivot. A second pass must reuse the
     * corrected points without translating the palette a second time. */
    const WeaponRig *r=weapon_rigs+958;
    const WeaponBladePoint *blade=weapon_blade_points+weapon_blade_profiles[958].first;
    for (p.strip=0;weapon_strips[p.strip].rig!=958;p.strip++) {}
    st.snapped_count=0;
    a->frame=++frame;
    rt->slash_active=true;
    for (int b=0;b<4;b++) for (int k=0;k<3;k++) {
        float sign=b==3 && k!=1 ? -1:1;
        rows[b][k][k]=r->scale*sign;
        rows[b][k][3]=r->bb[k]*sign+(1-sign)*blade[1].pos[k];
    }
    flush_test(&st);
    CHECK(!rt->weapon_live_valid && !g_valor_vfx.last_vert_count);
    snap_weapon(&st,&p);
    flush_test(&st);
    check_aura(rt);
    CHECK(rt->trail_count==1 && fabsf(rt->weapon_tip[2]-266.38456f)<.001f);
    float saved=rows[3][2][3];
    valor_ls_clear_live_weapon_axis(rt);
    snap_weapon(&st,&p);
    flush_test(&st);
    CHECK(rows[3][2][3]==saved && rt->weapon_live_valid && rt->trail_count==1);
    /* A first pass without the upcoming weapon must not consume the sample. */
    a->frame=++frame;
    flush_test(&st);
    CHECK(!rt->weapon_live_valid && !g_valor_vfx.last_vert_count);
    st.snapped_count=0;
    for (int b=0;b<4;b++) for (int k=0;k<3;k++) rows[b][k][3]-=k+2;
    rows[3][0][3]+=20;
    snap_weapon(&st,&p);
    flush_test(&st);
    CHECK(rt->trail_count==2 && rt->trail[1].tip[0]==rt->weapon_tip[0]);
    CHECK(rt->trail[0].age==rt->last_dt && rt->trail[1].age==0);
    frame++;
    publish_blade(st.snapped);
    flush_test(&st);
    CHECK(!rt->weapon_live_valid && rt->trail_count==2 && rt->trail[1].age==rt->last_dt);
    CHECK(g_valor_vfx.last_vert_count>0);
    for (unsigned j=0;j<g_valor_vfx.last_vert_count;j++) CHECK(vb[j].params[0]!=VALOR_EFX_BLADE_AURA);
    printf("[OK] %u rigs, mixed weights, moving hinge, crossed UVs, pass reuse and stale frame rejection\n",tested);
    rt->burst_playing=rt->gp_playing=rt->contour_playing=true;
    rt->sheath_alpha=rt->slash_spark_pulse=1;
    rt->trail_count=VALOR_SLASH_TRAIL_MAX;
    for (int i=0;i<rt->trail_count;i++) {
        rt->trail[i].tip[0]=i*10;
        rt->trail[i].tip[2]=200;
    }
    g_valor_params.burst_time_mode=1;
    rt->slash_active=false;
    float pts[8][3]={{0},{0,0,30},{0,0,60},{0,0,90},{0,0,120},{30,0,150},{60,0,160},{90,0,165}};
    g_valor_blade_frame=frame;
    for (unsigned n=6;n<=8;n+=2) {
        valor_ls_set_live_blade_curve(rt,pts,n);
        unsigned peak=0,peak_i=0;
        for (int i=0;i<=200;i++) {
            rt->burst_elapsed=i*.01f;
            flush_test(&st);
            if (g_valor_vfx.last_vert_count>peak) peak=g_valor_vfx.last_vert_count;
            if (indices>peak_i) peak_i=indices;
        }
        CHECK(peak<VALOR_VFX_MAX_VERTS && peak_i<VALOR_VFX_MAX_INDICES);
        printf("[OK] %u points, peak %u/%u vertices, %u/%u indices\n",n,peak,VALOR_VFX_MAX_VERTS,peak_i,VALOR_VFX_MAX_INDICES);
    }
    DeleteCriticalSection(&g_lock);
    return 0;
}
