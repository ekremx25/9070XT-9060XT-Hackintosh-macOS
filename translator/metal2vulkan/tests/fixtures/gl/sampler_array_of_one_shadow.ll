; The shadow map of ONE light as ANGLE writes it for WebGL (three.js: `uniform sampler2DShadow directionalShadowMap[1]`):
; the depth texture and its sampler are `array<..., 1>`, both byval. The metadata count of a one-element array is 1, the
; same as a plain parameter's, so only the parameter's own type says that the shader loads the sampler out of an array.
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64_v28-apple-macosx26.7.0"

declare { float, i8 } @air.sample_compare_depth_2d.f32(ptr addrspace(1), ptr addrspace(2), i32, <2 x float>, float, i1, <2 x i32>, i1, float, float, i32) #2

define <4 x float> @main0(<4 x float> %coord, ptr byval([1 x ptr addrspace(1)]) %map, ptr byval([1 x ptr addrspace(2)]) %cmp) #1 {
entry:
  %uv = shufflevector <4 x float> %coord, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %ref = extractelement <4 x float> %coord, i64 2
  %sampler.slot = getelementptr inbounds [1 x ptr addrspace(2)], ptr %cmp, i64 0, i64 0
  %sampler = load ptr addrspace(2), ptr %sampler.slot, align 8
  %map.slot = getelementptr inbounds [1 x ptr addrspace(1)], ptr %map, i64 0, i64 0
  %texture = load ptr addrspace(1), ptr %map.slot, align 8
  %lit = call { float, i8 } @air.sample_compare_depth_2d.f32(ptr addrspace(1) %texture, ptr addrspace(2) %sampler, i32 1, <2 x float> %uv, float %ref, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.000000e+00, float 0.000000e+00, i32 0) #1
  %value = extractvalue { float, i8 } %lit, 0
  %color = insertelement <4 x float> <float 0.0, float 0.0, float 0.0, float 1.0>, float %value, i64 0
  ret <4 x float> %color
}

attributes #1 = { nounwind }
attributes #2 = { nounwind memory(argmem: read) }

!air.fragment = !{!0}
!air.version = !{!12}
!air.language_version = !{!13}
!llvm.module.flags = !{}

!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!3 = !{!4, !5, !6}
!4 = !{i32 0, !"air.fragment_input", !"user(TEXCOORD0)", !"air.center", !"air.perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"coord"}
!5 = !{i32 1, !"air.texture", !"air.location_index", i32 2, i32 1, !"air.sample", !"air.arg_type_name", !"array<depth2d<float, sample>, 1>", !"air.arg_name", !"map"}
!6 = !{i32 2, !"air.sampler", !"air.location_index", i32 2, i32 1, !"air.arg_type_name", !"array<sampler, 1>", !"air.arg_name", !"cmp"}
!12 = !{i32 2, i32 8, i32 0}
!13 = !{!"Metal", i32 3, i32 2, i32 0}
