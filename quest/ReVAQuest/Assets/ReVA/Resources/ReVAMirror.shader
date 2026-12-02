// Image du jeu envoyée par le PC : couleur à gauche, alpha (gris) à droite.
// Dans Resources pour être incluse dans le build (Shader.Find).
// Macros stéréo : le Quest rend les deux yeux en une passe (Single Pass Instanced).
Shader "ReVA/Mirror"
{
    Properties { _MainTex ("Image", 2D) = "black" {} }
    SubShader
    {
        Tags { "Queue" = "Transparent" "RenderType" = "Transparent" "IgnoreProjector" = "True" }
        Cull Off
        ZWrite Off
        Blend SrcAlpha OneMinusSrcAlpha
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_TexelSize;

            struct appdata
            {
                float4 vertex : POSITION;
                float2 uv : TEXCOORD0;
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };

            struct v2f
            {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                UNITY_VERTEX_OUTPUT_STEREO
            };

            v2f vert (appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.uv;
                return o;
            }

            fixed4 frag (v2f i) : SV_Target
            {
                // Une demi-texel de marge : pas de fuite d'une moitié sur l'autre.
                float m = _MainTex_TexelSize.x;
                float u = clamp(i.uv.x * 0.5, m, 0.5 - m);
                fixed3 c = tex2D(_MainTex, float2(u, i.uv.y)).rgb;
                fixed a = tex2D(_MainTex, float2(u + 0.5, i.uv.y)).r;
                return fixed4(c, a);
            }
            ENDCG
        }
    }
}
