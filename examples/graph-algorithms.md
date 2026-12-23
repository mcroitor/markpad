# Introduction to Graph Algorithms

How many stops separate **A** from **F**? A transit map turns this question into a shortest path problem. Each station is a vertex, and each direct connection is an edge.

![Six stations with the route A–B–D–F highlighted](network.png)

## Reading the graph

The map represents an undirected graph $G = (V, E)$. A train can travel along each edge in either direction. The **degree** of a station is the number of its direct neighbors.

| Station | Neighbors | Degree |
| --- | --- | --- |
| A | B, C | 2 |
| B | A, D, E | 3 |
| C | A, E | 2 |
| D | B, F | 2 |
| E | B, C, F | 3 |
| F | D, E | 2 |

> [!TIP]
> Check the table by adding the degrees. Every connection appears twice, once at each end.

The sum is 14, so the network has seven connections. Can you remove one of them and still reach every station from A?

<!-- pagebreak -->

## Measuring a path

Let $P = (v_0, v_1, \ldots, v_k)$ be a path. Its length counts the edges between consecutive vertices. If each edge has a travel time $w(u,v)$, the total time is

$$
T(P) = \sum_{i=0}^{k-1} w(v_i, v_{i+1}).
$$

The fastest route minimizes this sum over the set of paths from the starting station $s$ to the destination $t$.

$$
d(s,t) = \min_{P \in \mathcal{P}(s,t)} T(P)
$$

### Counting stops

Give each edge a weight of one. For the highlighted route, the sum becomes

$$
d(A,F) = w(A,B) + w(B,D) + w(D,F) = 3.
$$

To prove that three is optimal, look at the neighbors of A and F. There is no direct edge between them, and their neighbor sets have no common station.

$$
\{B,C\} \cap \{D,E\} = \varnothing
$$

This rules out every route of length one or two. The highlighted path supplies the matching upper bound.

> [!NOTE]
> A shortest path need not be unique. The routes A–B–E–F and A–C–E–F also take three steps.

<!-- pagebreak -->

## Breadth-first search

Start with A in a queue. Each time you remove a station, add its unvisited neighbors to the back. The queue visits the network in layers:

```mermaid
flowchart LR
    A["0 · A"] --> B["1 · B, C"]
    B --> D["2 · D, E"]
    D --> F["3 · F"]
```

### A queue in C++

Number the stations from zero. For an adjacency list `graph`, the following function returns the distance from `start` to every vertex. Unreachable vertices keep the value `-1`.

```cpp
std::vector<int> distances(
    const std::vector<std::vector<int>>& graph, int start) {
    std::vector<int> dist(graph.size(), -1);
    std::queue<int> pending;
    pending.push(start);
    dist[start] = 0;

    while (!pending.empty()) {
        int u = pending.front();
        pending.pop();
        for (int v : graph[u]) {
            if (dist[v] != -1) continue;
            dist[v] = dist[u] + 1;
            pending.push(v);
        }
    }
    return dist;
}
```

> [!IMPORTANT]
> Mark a station as visited when you enqueue it. Otherwise two stations in the same layer can add it twice.

Each vertex enters the queue once, and each undirected edge is examined twice. The running time is $O(|V| + |E|)$.
