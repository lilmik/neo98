#version 450
// Direct3D fixed-function vertices using the guest's original FVF layout.
layout(location = 0) in vec4 position;
layout(location = 1) in vec3 weights;
layout(location = 2) in vec3 vertex_normal;
layout(location = 3) in vec4 color;
layout(location = 4) in vec4 secondary;
layout(location = 5) in float point_size;
layout(location = 6) in vec4 coords[8];

layout(location = 0) noperspective out vec4 diffuse;
layout(location = 1) noperspective out vec4 specular;
layout(location = 2) out vec4 texcoord[8];
layout(location = 10) out float depth;
layout(location = 11) out float eye_w;
#ifdef NEO98_FRAGMENT_CLIP
layout(location = 12) out vec4 clip_distance0;
layout(location = 13) out vec2 clip_distance1;
out gl_PerVertex { vec4 gl_Position; float gl_PointSize; };
#else
out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[6]; };
#endif

struct Light
{
    vec4 diffuse, specular, ambient;
    vec4 position_range, direction_falloff, attenuation_type, cone;
};

layout(std140, set = 0, binding = 2) uniform VertexState
{
    mat4 world[4], worldview[4], normals[4];
    mat4 projection, texture_matrix[8];
    vec4 clip_planes[6];
    vec4 viewport, point_fog, density_power;
    vec4 material[4], ambient;
    uvec4 attributes, blend_lighting, light_flags, material_source, depth_clip_tex;
    uvec4 texture_stage[8];
    Light lights[32];
} u;

vec3 normal_or_zero(vec3 v)
{
    float n = length(v);
    return n > 0.0 ? v / n : v;
}

vec4 source(uint i)
{
    uint mode = u.material_source[i];
    if (mode == 1u && u.attributes.y != 0u)
        return diffuse;
    if (mode == 2u && u.attributes.z != 0u)
        return specular;
    return u.material[i];
}

float fog(uint mode, float d)
{
    float start = u.point_fog.z, end = u.point_fog.w;
    float density = u.density_power.x;
    float f = mode == 3u ? (end - d) / max(end - start, 1e-6)
            : mode == 1u ? exp(-density * d)
                         : exp(-density * density * d * d);
    return clamp(f, 0.0, 1.0);
}

void lighting(vec4 eye, vec3 normal)
{
    vec4 md = source(0u), ms = source(1u), ma = source(2u), me = source(3u);
    vec4 ambient = u.ambient, lit = vec4(0), shiny = vec4(0);
    vec3 viewer = u.light_flags.y != 0u ? normal_or_zero(-eye.xyz) : vec3(0, 0, -1);
    for (uint i = 0u; i < u.light_flags.x; ++i)
    {
        Light light = u.lights[i];
        vec3 dir = light.direction_falloff.xyz;
        vec3 to = -dir;
        float strength = 1.0;
        if (light.attenuation_type.w != 3.0)
        {
            vec3 delta = light.position_range.xyz - eye.xyz;
            float dist = length(delta);
            if (light.position_range.w > 0.0 && dist > light.position_range.w)
                continue;
            to = dist > 0.0 ? delta / dist : vec3(0, 0, -1);
            vec3 a = light.attenuation_type.xyz;
            float attenuation = a.x + a.y * dist + a.z * dist * dist;
            strength = attenuation > 0.0 ? 1.0 / attenuation : 1.0;
            if (light.attenuation_type.w == 2.0)
            {
                float rho = dot(-to, dir);
                float outer = light.cone.x, inner = light.cone.y;
                if (rho <= outer)
                    continue;
                if (rho < inner)
                    strength *= pow((rho - outer) / max(inner - outer, 1e-6), light.direction_falloff.w);
            }
        }
        float ndl = max(dot(normal, to), 0.0);
        ambient += light.ambient * strength;
        lit += light.diffuse * (ndl * strength);
        if (u.light_flags.z != 0u && ndl > 0.0)
        {
            float base = max(dot(normal, normal_or_zero(to + viewer)), 0.0);
            float power = u.density_power.y;
            float shine = power == 0.0 ? 1.0 : pow(base, power);
            shiny += light.specular * (shine * strength);
        }
    }
    diffuse = clamp(vec4((me + (ambient * ma + lit * md)).rgb, md.a), 0.0, 1.0);
    specular = clamp(vec4((shiny * ms).rgb, 1), 0.0, 1.0);
}

void main()
{
    diffuse = u.attributes.y != 0u ? color.bgra : vec4(1);
    specular = u.attributes.z != 0u ? secondary.bgra : vec4(0, 0, 0, 1);
    gl_PointSize = clamp(u.attributes.w != 0u ? point_size : 1.0, u.point_fog.x, u.point_fog.y);
#ifdef NEO98_FRAGMENT_CLIP
    clip_distance0 = vec4(1.0);
    clip_distance1 = vec2(1.0);
#else
    for (uint i = 0u; i < 6u; ++i)
        gl_ClipDistance[i] = 1.0;
#endif

    vec4 eye = vec4(0), world = vec4(0);
    vec3 normal = vec3(0);
    if (u.attributes.x != 0u)
    {
        float w = position.w != 0.0 ? 1.0 / position.w : 1.0;
        vec2 screen = ((position.xy - u.viewport.xy + vec2(0.5)) * 2.0 / u.viewport.zw - 1.0) * w;
        gl_Position = vec4(screen, position.z * w, w);
        depth = u.depth_clip_tex.y != 0u ? w : position.z;
    }
    else
    {
        vec4 p = vec4(position.xyz, 1);
        vec4 n = vec4(u.blend_lighting.y != 0u ? vertex_normal : vec3(0), 0);
        float left = 1.0;
        for (uint i = 0u; i <= u.blend_lighting.x; ++i)
        {
            float weight = left;
            if (i < u.blend_lighting.x)
            {
                weight = weights[i];
                left -= weight;
            }
            if (u.depth_clip_tex.z != 0u)
                world += (u.world[i] * p) * weight;
            eye += (u.worldview[i] * p) * weight;
            normal += (u.normals[i] * n).xyz * weight;
        }
        if (u.blend_lighting.z != 0u)
            normal = normal_or_zero(normal);
        if (u.blend_lighting.w != 0u)
            lighting(eye, normal);
        if (u.light_flags.w != 0u)
            specular.a = fog(u.light_flags.w, u.density_power.z != 0.0 ? length(eye.xyz) : abs(eye.z));

        gl_Position = u.projection * eye;
        depth = u.depth_clip_tex.x != 0u ? eye.z
              : gl_Position.w != 0.0 ? gl_Position.z / gl_Position.w : 0.0;
        gl_Position.x += gl_Position.w / u.viewport.z;
        gl_Position.y = -gl_Position.y + gl_Position.w / u.viewport.w;

#ifdef NEO98_FRAGMENT_CLIP
        for (uint i = 0u; i < 4u; ++i)
            if ((u.depth_clip_tex.z & (1u << i)) != 0u)
                clip_distance0[i] = dot(world, u.clip_planes[i]);
        for (uint i = 0u; i < 2u; ++i)
            if ((u.depth_clip_tex.z & (1u << (i + 4u))) != 0u)
                clip_distance1[i] = dot(world, u.clip_planes[i + 4u]);
#else
        for (uint i = 0u; i < 6u; ++i)
            if ((u.depth_clip_tex.z & (1u << i)) != 0u)
                gl_ClipDistance[i] = dot(world, u.clip_planes[i]);
#endif
    }
    eye_w = gl_Position.w;

    for (uint stage = 0u; stage < 8u; ++stage)
    {
        vec4 t = vec4(0);
        if (stage < u.depth_clip_tex.w)
        {
            uvec4 st = u.texture_stage[stage];
            t = vec4(0, 0, 1, 0);
            if (u.attributes.x == 0u && st.y == 1u)
                t = vec4(normal, 0);
            else if (u.attributes.x == 0u && st.y == 2u)
                t = eye;
            else if (u.attributes.x == 0u && st.y == 3u)
            {
                vec3 e = normal_or_zero(eye.xyz);
                t = vec4(e - normal * (2.0 * dot(e, normal)), 0);
            }
            else if (st.z == 1u)
                t = vec4(coords[st.x].x, 1, 0, 0);
            else if (st.z == 2u)
                t = vec4(coords[st.x].xy, 1, 0);
            else if (st.z == 3u)
                t = vec4(coords[st.x].xyz, 1);
            else if (st.z == 4u)
                t = coords[st.x];
            if (u.attributes.x == 0u && st.y != 0u)
                t.w = 1.0;
            if (st.w != 0u)
                t = u.texture_matrix[stage] * t;
        }
        texcoord[stage] = t;
    }
}
