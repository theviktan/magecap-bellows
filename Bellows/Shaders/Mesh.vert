#version 460
#extension GL_GOOGLE_include_directive : require
// Shared vertex shader for the depth prepass, the forward lighting pass and the transparent pass. Static
// meshes are drawn instanced: each copy's transform and entity ID come from the instance stream.

#define BELLOWS_VERTEX_SHADER
#include "SceneBindings.glsl"
#include "MeshUVMaps.glsl"

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Tangent;
layout(location = 3) in vec2 a_TexCoord;
layout(location = 4) in mat4 a_Model;		// Per instance (locations 4 to 7)
layout(location = 8) in uint a_EntityID;	// Per instance
layout(location = 9) in mat4 a_PreviousModel;	// Per instance (locations 9 to 12): last frame's transform

layout(location = 0) out vec3 v_WorldPosition;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec4 v_Tangent;
layout(location = 3) out vec2 v_TexCoord;
layout(location = 4) out float v_ViewDepth;
layout(location = 5) flat out uint v_EntityID;
layout(location = 6) out vec4 v_UVMaps[UV_MAP_VECTORS];	// UV maps 1 to 7 (locations 6 to 9)
layout(location = 10) out vec4 v_CurrentClip;	// Unshifted, now and last frame: the prepass's motion vectors
layout(location = 11) out vec4 v_PreviousClip;
layout(location = 12) out vec4 v_Color;		// The point color (white for none)

// The prepass and lighting pass must produce bit-identical depth for EQUAL depth testing.
invariant gl_Position;

#ifdef BELLOWS_CUSTOM
// A custom shader (Bellows compiles this file again with the .bshader's code; the built-in build has none).
#include "BellowsCustom.glsl"
#endif

void main()
{
	vec3 position = a_Position;
	vec3 objectNormal = a_Normal;
	vec2 texCoord = a_TexCoord;
	vec4 color = LoadColor();
#ifdef BELLOWS_CUSTOM
	// The custom shader's vertex() moves the point (and its normal, UV and color) in the mesh's own space.
	VERTEX = position;
	NORMAL = objectNormal;
	UV = texCoord;
	COLOR = color;
	TIME = u_Frame.CustomShaderParams.w;
	BellowsCustomVertex();
	position = VERTEX;
	objectNormal = NORMAL;
	texCoord = UV;
	color = COLOR;
#endif
	// Where the point was last frame, for TAA's motion vectors: a custom vertex() that moves points over
	// time runs again with last frame's TIME.
	vec3 previousPosition = position;
#ifdef BELLOWS_CUSTOM
	if (u_Frame.TemporalParams.x > 0.5)
	{
		VERTEX = a_Position;
		NORMAL = a_Normal;
		UV = a_TexCoord;
		COLOR = LoadColor();
		TIME = u_Frame.CustomShaderPrevious.x;
		BellowsCustomVertex();
		previousPosition = VERTEX;
	}
#endif
	vec4 worldPosition = a_Model * vec4(position, 1.0);
	// The cofactor matrix carries normals through any scale, mirrored or squashed flat, without an inverse.
	mat3 model = mat3(a_Model);
	mat3 normalMatrix = mat3(cross(model[1], model[2]), cross(model[2], model[0]), cross(model[0], model[1]));
	if (determinant(model) < 0.0)
		normalMatrix = -normalMatrix;

	v_WorldPosition = worldPosition.xyz;
	v_Normal = normalize(normalMatrix * objectNormal);
	// A mirrored transform flips the bitangent the fragment shader rebuilds from the normal and tangent.
	v_Tangent = vec4(normalize(model * a_Tangent.xyz), determinant(model) < 0.0 ? -a_Tangent.w : a_Tangent.w);
	v_TexCoord = texCoord;
	LoadUVMaps(a_TexCoord, v_UVMaps);
	v_Color = color;
	v_ViewDepth = -(u_Frame.View * worldPosition).z;
	v_EntityID = a_EntityID;

	v_CurrentClip = u_Frame.UnjitteredViewProjection * worldPosition;
	v_PreviousClip = u_Frame.PreviousViewProjection * (a_PreviousModel * vec4(previousPosition, 1.0));

	gl_Position = u_Frame.ViewProjection * worldPosition;
}
