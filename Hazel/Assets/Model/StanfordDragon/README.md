# Stanford Dragon

模型来自 [Stanford University Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/)，使用[重建模型压缩包](https://graphics.stanford.edu/pub/3Dscanrep/dragon/dragon_recon.tar.gz)中的 `dragon_recon/dragon_vrip.ply`。

`StanfordDragon.glb` 保留 PLY 中的 437,645 个顶点和 871,414 个三角形。转换时沿 XZ 居中、将最低点移到 Y = 0，等比缩放到最大边长 2，补充面积加权的顶点法线和无贴图材质。原始扫描含小孔，另有 108 个零面积三角形，排查裂缝时请先对照 LOD 0。

根据[斯坦福扫描库使用说明](https://graphics.stanford.edu/data/3Dscanrep/#acknowledge)，可用于研究和免费再分发，使用时请注明来源。商业用途或随付费产品发布前需获得斯坦福许可。
