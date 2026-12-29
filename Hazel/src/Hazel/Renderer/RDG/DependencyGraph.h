#pragma once
#include <cstdint>

namespace GameEngine
{
    class DependencyGraph
    {
    public:
        typedef uint32_t NodeID;
        typedef uint32_t EdgeID;

        class Edge;

        class Node
        {
        public:
            virtual ~Node() = default;

            inline NodeID ID() { return id; }

            template<typename Type = Edge>
            std::vector<Type*> InEdges() { return graph->InEdges<Type>(ID()); }

            template<typename Type = Edge>
            std::vector<Type*> OutEdges() { return graph->OutEdges<Type>(ID()); }

        private:
            NodeID id;
            DependencyGraph* graph;

            friend class DependencyGraph;
        };
        typedef Node* NodeRef;

        class Edge
        {
        public:
            virtual ~Edge() = default;

            inline EdgeID ID() { return id; }

            template<typename Type = Node>
            inline Type* From() { return graph->GetNode<Type>(from); }

            template<typename Type = Node>
            inline Type* To() { return graph->GetNode<Type>(to); }

        private:
            EdgeID id;
            NodeID from;
            NodeID to;
            DependencyGraph* graph;

            friend class DependencyGraph;
        };
        typedef Edge* EdgeRef;

    public:
        DependencyGraph() = default;
        ~DependencyGraph();

        NodeID Insert();
        size_t NodeCount() const { return nodes.size(); }

        void Clear();

        void Link(NodeRef from, NodeRef to, EdgeRef edge);

        void Remove(NodeRef node) { return Remove(node->ID()); }         // 删除时会自动删除相关联的边并析构
        void Remove(NodeID id);

        template<typename Type = Node, typename... Args>
        Type* CreateNode(Args&&... args)
        {
            Type* node = new Type(std::forward<Args>(args)...);
            node->id = nodes.size();
            node->graph = this;
            nodes.push_back(node);

            outEdges[node->id] = {};
            inEdges[node->id] = {};

            return node;
        }

        template<typename Type = Edge, typename... Args>
        Type* CreateEdge(Args&&... args)
        {
            Type* edge = new Type(std::forward<Args>(args)...);
            edge->id = edges.size();
            edge->graph = this;
            edges.push_back(edge);

            return edge;
        }

        template<typename Type = Node>
        inline Type* GetNode(NodeID id)
        {
            return dynamic_cast<Type*>(nodes[id]);
        }

        template<typename Type = Node>
        inline std::vector<Type*> GetNodes()
        {
            std::vector<Type*> castNodes;
            for (auto& node : nodes)
            {
                Type* castNode = dynamic_cast<Type*>(node);
                if (castNode != nullptr)    castNodes.push_back(castNode);
            }
            return castNodes;
        }

        template<typename Type = Edge>
        inline Type* GetEdge(EdgeID id)
        {
            return dynamic_cast<Type*>(edges[id]);
        };

        template<typename Type = Edge>
        inline std::vector<Type*> GetEdges()
        {
            std::vector<Type*> castEdges;
            for (auto& edge : edges)
            {
                Type* castEdge = dynamic_cast<Type*>(edge);
                if (castEdge != nullptr)    castEdges.push_back(castEdge);
            }
            return castEdges;
        }

        template<typename Type = Edge>
        std::vector<Type*> OutEdges(NodeID id)
        {
            std::vector<Type*> edges;
            for (auto& edgeID : outEdges[id])
            {
                Type* edge = dynamic_cast<Type*>(GetEdge(edgeID));
                if (edge) edges.push_back(edge);
            }
            return  edges;
        }

        template<typename Type = Edge>
        std::vector<Type*> InEdges(NodeID id)
        {
            std::vector<Type*> edges;
            for (auto& edgeID : inEdges[id])
            {
                Type* edge = dynamic_cast<Type*>(GetEdge(edgeID));
                if (edge) edges.push_back(edge);
            }
            return  edges;
        }

        template<typename Type = Edge>
        std::vector<Type*> OutEdges(NodeRef node)
        {
            return OutEdges<Type>(node->ID());
        }

        template<typename Type = Edge>
        std::vector<Type*> InEdges(NodeRef node)
        {
            return InEdges<Type>(node->ID());
        }

    private:
        std::vector<EdgeRef> edges;
        std::vector<NodeRef> nodes;

        // 记录每个Node的出边和入边，用于遍历
        std::unordered_map<NodeID, std::set<EdgeID>> outEdges;   
        std::unordered_map<NodeID, std::set<EdgeID>> inEdges;
    };
    typedef std::shared_ptr<DependencyGraph> DependencyGraphRef;









}
