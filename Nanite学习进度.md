# Nanite 学习进度

当前目标是对照 UE 5.9，在 `D:\AAA_GameEngine_Dev` 里用 C++17 走通三角形 Mesh 的分簇流程。UE 参考源码在 `E:\UE59`。项目已经实现**叶子 Cluster、Group 创建、合并简化和父 Cluster 生成**。[项目入口](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/ClusterDAG.cpp:366)

## 已实现

| 阶段 | 做了什么 |
| --- | --- |
| 共享边邻接 | `BuildTriangleAdjacency()` 对有向边的端点位置做哈希，再查反向边并比较端点。边编号 `e = 3 * TriIndex + Corner`，`e / 3` 是所属三角形。`FAdjacency` 支持一条边匹配多个反向边。 |
| 并查集 | `BuildTriangleComponents()` 用共享边连接原始三角形编号。A 和 B 共享一条边、B 和 C 共享另一条边，A、B、C 也属于同一连通分量。这个阶段在创建 `FGraphPartitioner` 之前完成。 |
| Morton 排序 | `SortTrianglesByMorton()` 按三角形中心的 Morton 编码排序。`Indexes[NodeIndex]` 得到原始三角形编号，`SortedTo[TriangleIndex]` 得到当前图节点编号。 |
| 组装 CSR 图 | 一个节点对应一个三角形。`Adjacency` 保存邻居节点编号，`AdjacencyCost` 保存对应边权重。节点 `i` 的邻居在 `[AdjacencyOffset[i], AdjacencyOffset[i + 1])`。偏移数组有 `Num + 1` 项。共享边权重为 `260`，同一对三角形有多条共享边时累加权重。 |
| 递归图分区 | `PartitionStrict()` 单线程调用 `METIS_PartGraphRecursive()` 二分带权图，每组最多 `128` 个三角形。`124` 用于估算目标分区大小。较大的子图重建 CSR 后继续二分，无边子图按当前顺序切分。 |
| 分区结果 | 同组的原始三角形编号在 `Indexes` 中连续存放。`Ranges` 记录每组的 `[Begin, End)`，`SortedTo` 按分区后的顺序重建。三者目前都在 `FClusterDAG::AddMesh()` 的局部 `Partitioner` 中。 |
| 叶子簇 | 每个 `FClusterDAG` 处理一个 Mesh。`AddMesh()` 按 `Ranges` 构造叶子簇，直接写入 `Clusters`。 |
| 当前层分组 | `ReduceMesh()` 从全部叶子簇开始，按每组最多 32 个 Cluster 创建 `FClusterGroup`，并把子簇编号写入 `Children`。 |
| Cluster 级邻接分组 | 当当前层超过 32 个 Cluster 时，读取每个 Cluster 的跨簇边，按边端点匹配 Cluster 邻接关系，构建 Cluster CSR 图并用 `FGraphPartitioner` 划分 Group。 |
| 父簇生成 | `ReduceGroup()` 合并 Group 子簇，用简化器减少三角形，再重新分簇生成父 Cluster。父簇写入 `Clusters`，并通过 `GeneratingGroupIndex` 关联生成它的 Group。 |
| 固定 LOD 预览 | 在模型组件勾选 `Use Nanite`，通过 `Nanite LOD` 选层。`NaniteRuntime::BuildMeshForLOD()` 读取 `.hNanite` 的层级叶节点，选取目标层和更细层中已停止简化的 Group，复用 Root Page，按需读取其余页。返回的 `FLODPreview` 包含合并后的 Mesh 和逐三角形的 Cluster ID，供 `Show Nanite Clusters` 着色。 |

`NaniteBuilder::BuildNanite()` 创建局部 `FClusterDAG` 并调用 `AddMesh()`。`FCluster` 的三角形上限为 `128`。[NaniteBuilder.cpp](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/NaniteBuilder.cpp:8) · [Cluster.h](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/Cluster.h:16) · [ClusterDAG.h](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/ClusterDAG.h:13)

项目代码可按顺序看 [ClusterDAG.cpp](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/ClusterDAG.cpp:15)、[TriangleUtils.h](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Utils/TriangleUtils.h:21)、[GraphPartitioner.h](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/GraphPartitioner.h:16) 和 [GraphPartitioner.cpp](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/GraphPartitioner.cpp:10)。

## 已读过的 UE 代码

- `BuildIntermediateResources()` 是构建入口之一。读过 `FInputMeshData` 的顶点属性、三角形索引、Section 与逐三角形材质编号，以及 assembly、Curve 和位移预处理在输入阶段的位置。[UE NaniteBuilder.cpp](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/NaniteBuilder.cpp:604)
- `BuildLocalityLinks()` 先做 Morton 排序，再用局部的 `IslandRuns` 跳过排序中连续属于同一连通分量的三角形，从其他分量里找空间上近的候选。UE 把这些弱链接以权重 `1` 写进图。项目目前实现了排序，弱链接留待后续。[UE GraphPartitioner.h](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/GraphPartitioner.h:77)
- `PartitionStrict()` 调用 METIS 做每次二分。UE 决定何时停止拆分、怎样重排三角形、怎样生成 `Ranges`。[UE 图分区](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/GraphPartitioner.cpp:127)

## 叶子 Cluster 构建

对照 UE `FClusterDAG::AddMesh()` 中分区后的循环，以及 `FCluster` 的**三角形构造函数**。[UE 构建入口](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/ClusterDAG.cpp:194) · [UE 三角形构造函数](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/Cluster.cpp:197)

1. 分区成功后遍历 `Ranges`，每个区间构造一个叶子 Cluster 并追加到 `FClusterDAG::Clusters`。对每个 `i`，通过 `Indexes[i]` 取原始三角形，再从 `Mesh.index[3 * TriIndex + Corner]` 取原始顶点编号。
2. 建立原始顶点编号到簇内顶点编号的映射。同一原始顶点在簇内只复制一次，三角形索引写簇内编号。用簇内位置计算包围盒。
3. 按原始有向边查 `Adjacency`。将邻居三角形通过 `SortedTo` 映射到分区后的下标，落在 `[Begin, End)` 外就累加这条边的跨簇邻居数。没有匹配邻居的开放边在 UE 这项计数中为 `0`。
4. 簇内记录包围盒和最长边长度。`AddMesh()` 把边长取负，沿用 UE 的叶子簇标记。项目用串行循环和整数簇编号。当前 `Mesh` 输入没有逐三角形材质编号。[项目 FCluster 构造](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/Nanite/Cluster.cpp:13)

## 下一步

叶子簇之后再看 Cluster Group、组内合并与减面。UE 的 Group 继续用 METIS 划分簇图，减面走 `FMeshSimplifier` 的 QEM，父级 `LODError` 取本次减面误差和子簇误差的最大值。这些步骤目前停留在源码阅读阶段。[UE Group](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/ClusterDAG.cpp:753) · [UE 减面与误差](E:/UE59/Engine/Source/Developer/NaniteBuilder/Private/ClusterDAG.cpp:1470)

## 运行入口和验证

- 在编辑器打开 **View → Nanite Debug**。面板只列出已序列化的模型。通过 **View → Serialization Manager** 序列化后，回 Nanite 面板点 **Refresh**，再对对应的 `.hModel` 点 **Partition**。[View 菜单](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Editor/PanelManager.cpp:418) · [分区按钮](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Editor/Panels/NanitePanel.cpp:63)
- 调用链是 `NanitePanel` → `AssetManager::BuildNaniteForSerializedModel()` → `NaniteBuilder::BuildNanite()` → `FClusterDAG::AddMesh()`。`AddMesh()` 分区成功后构建叶子簇。[资产入口](D:/AAA_GameEngine_Dev/Hazel/src/Hazel/Asset/AssetManager.cpp:12)
- 此前 Hazel Debug x64 编译通过。临时运行测试覆盖了空图、`128` 和 `129` 节点、无边图、较大的连通图，以及含非流形边和退化三角形的 Mesh。验证过 `Ranges` 完整覆盖输入，每组满足上限，且 `Indexes` 与 `SortedTo` 互为映射。面板筛选也用已序列化的 Cube 和未序列化的 DamagedHelmet 验证过。
- 工程用 `vendor\premake\bin\premake5.exe vs2026` 生成，当前编译工具集是 v145。METIS 和 GKlib 的 Windows x64 库已放在项目本地。[Hazel 构建配置](D:/AAA_GameEngine_Dev/Hazel/premake5.lua)

## 新窗口开场白

> 先读项目根目录的 `Nanite学习进度.md`。项目已走通叶子 Cluster、Group 和父 Cluster 的简化生成。接下来对照 UE，补充 Cluster 之间的跨簇邻接图分组、严格的目标父簇数量和更完整的属性/材质处理。运行时编码暂未实现。
