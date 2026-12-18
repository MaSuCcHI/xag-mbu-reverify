#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/topo_view.hpp>

namespace caterpillar
{

struct mbu_rewrite_params
{
  /* Pass A: Flatten single-fanout XOR trees, cancel duplicate literals, and
   * re-associate exclusively-owned AND leaves together (sorted by ASAP depth)
   * so proposal2_mapping_strategy can promote them into 0T MBU folding chains. */
  bool enable_xor_reassociation{true};

  /* Pass B: Rebuild XAG in demand-driven chain-local topological order so
   * sibling ANDs feeding a foldable XOR are emitted right next to their XOR. */
  bool enable_chain_local_order{true};

  /* Pass D (optional): Factor (a & b) ^ (a & c) -> a & (b ^ c) among
   * exclusively-owned AND leaves inside an XOR cone (saves 4T + 1 ancilla). */
  bool enable_and_factoring{false};
};

namespace detail
{

inline std::vector<uint32_t> compute_asap_and_levels( mockturtle::xag_network const& xag )
{
  mockturtle::topo_view topo{xag};
  std::vector<uint32_t> lvl( xag.size(), 0u );
  topo.foreach_gate( [&]( auto const& n ) {
    uint32_t mx = 0u;
    xag.foreach_fanin( n, [&]( auto const& f ) {
      mx = std::max( mx, lvl[xag.node_to_index( xag.get_node( f ) )] );
    } );
    lvl[xag.node_to_index( n )] = mx + ( xag.is_and( n ) ? 1u : 0u );
  } );
  return lvl;
}

/* Demand-driven DFS topological reordering: visits lighter subtrees first
 * (Sethi-Ullman / Pebbling style) to minimize peak live ancilla qubits. */
inline mockturtle::xag_network reorder_chain_local( mockturtle::xag_network const& src )
{
  const uint32_t N = src.size();
  auto lvl = compute_asap_and_levels( src );

  /* Estimate subtree AND weight for Sethi-Ullman ordering */
  std::vector<uint32_t> weight( N, 0u );
  {
    mockturtle::topo_view topo{src};
    topo.foreach_gate( [&]( auto const& n ) {
      uint32_t idx = src.node_to_index( n );
      uint32_t w = src.is_and( n ) ? 1u : 0u;
      src.foreach_fanin( n, [&]( auto const& f ) {
        auto cn = src.get_node( f );
        if ( !src.is_pi( cn ) && !src.is_constant( cn ) )
          w += weight[src.node_to_index( cn )];
      } );
      weight[idx] = w;
    } );
  }

  mockturtle::xag_network dst;
  std::vector<mockturtle::xag_network::signal> sig_map( N );
  std::vector<bool> visited( N, false );

  /* Map constants and PIs */
  auto c0 = src.get_constant( false );
  sig_map[src.node_to_index( src.get_node( c0 ) )] = dst.get_constant( false );
  visited[src.node_to_index( src.get_node( c0 ) )] = true;

  src.foreach_pi( [&]( auto const& n ) {
    uint32_t idx = src.node_to_index( n );
    sig_map[idx] = dst.create_pi();
    visited[idx] = true;
  } );

  auto emit_node = [&]( auto&& self, mockturtle::xag_network::node const& n ) -> void {
    uint32_t idx = src.node_to_index( n );
    if ( visited[idx] )
      return;

    std::vector<mockturtle::xag_network::signal> fanins;
    src.foreach_fanin( n, [&]( auto const& f ) { fanins.push_back( f ); } );

    /* Visit children in order of (weight, level) ascending so smaller/ready
     * AND cones are computed and immediately consumed before starting new ones. */
    std::vector<size_t> order = {0, 1};
    auto n0 = src.get_node( fanins[0] );
    auto n1 = src.get_node( fanins[1] );
    auto key0 = std::make_pair( weight[src.node_to_index( n0 )], lvl[src.node_to_index( n0 )] );
    auto key1 = std::make_pair( weight[src.node_to_index( n1 )], lvl[src.node_to_index( n1 )] );
    if ( key1 < key0 )
      std::swap( order[0], order[1] );

    for ( size_t k : order )
    {
      self( self, src.get_node( fanins[k] ) );
    }

    auto map_sig = [&]( mockturtle::xag_network::signal const& f ) {
      auto s = sig_map[src.node_to_index( src.get_node( f ) )];
      return src.is_complemented( f ) ? !s : s;
    };

    auto s0 = map_sig( fanins[0] );
    auto s1 = map_sig( fanins[1] );
    sig_map[idx] = src.is_and( n ) ? dst.create_and( s0, s1 ) : dst.create_xor( s0, s1 );
    visited[idx] = true;
  };

  /* Visit POs sorted by ascending AND-depth so shallow outputs finish first */
  std::vector<mockturtle::xag_network::signal> pos;
  src.foreach_po( [&]( auto const& f ) { pos.push_back( f ); } );

  std::vector<size_t> po_order( pos.size() );
  for ( size_t i = 0; i < pos.size(); ++i )
    po_order[i] = i;
  std::stable_sort( po_order.begin(), po_order.end(), [&]( size_t a, size_t b ) {
    return lvl[src.node_to_index( src.get_node( pos[a] ) )] <
           lvl[src.node_to_index( src.get_node( pos[b] ) )];
  } );

  for ( size_t idx : po_order )
  {
    emit_node( emit_node, src.get_node( pos[idx] ) );
  }

  for ( auto const& f : pos )
  {
    auto s = sig_map[src.node_to_index( src.get_node( f ) )];
    dst.create_po( src.is_complemented( f ) ? !s : s );
  }

  return mockturtle::cleanup_dangling( dst );
}

/* Pass A (+ optional Pass D): Re-associate maximal single-fanout XOR trees so
 * exclusively-owned AND leaves are grouped together into foldable MBU chains. */
inline mockturtle::xag_network reassociate_xor_cones( mockturtle::xag_network const& src,
                                                      bool enable_and_factoring )
{
  const uint32_t N = src.size();
  auto lvl = compute_asap_and_levels( src );

  std::set<uint32_t> po_nodes;
  src.foreach_po( [&]( auto const& f ) {
    po_nodes.insert( src.node_to_index( src.get_node( f ) ) );
  } );

  /* A node is an internal XOR that can be flattened into its parent XOR if it is
   * an XOR gate with fanout_size == 1 and is not itself a PO driver. */
  auto is_flattenable_xor = [&]( uint32_t idx ) -> bool {
    auto n = src.index_to_node( idx );
    return src.is_xor( n ) && src.fanout_size( n ) == 1 && po_nodes.count( idx ) == 0;
  };

  auto is_exclusive_and = [&]( uint32_t idx ) -> bool {
    auto n = src.index_to_node( idx );
    return src.is_and( n ) && src.fanout_size( n ) == 1 && po_nodes.count( idx ) == 0;
  };

  mockturtle::xag_network dst;
  std::vector<mockturtle::xag_network::signal> sig_map( N );
  std::vector<bool> built( N, false );

  auto c0 = src.get_constant( false );
  uint32_t c0_idx = src.node_to_index( src.get_node( c0 ) );
  sig_map[c0_idx] = dst.get_constant( false );
  built[c0_idx] = true;

  src.foreach_pi( [&]( auto const& n ) {
    uint32_t idx = src.node_to_index( n );
    sig_map[idx] = dst.create_pi();
    built[idx] = true;
  } );

  mockturtle::topo_view topo{src};
  topo.foreach_gate( [&]( auto const& n ) {
    uint32_t idx = src.node_to_index( n );

    /* Skip internal XORs that will be flattened into their unique parent XOR */
    if ( is_flattenable_xor( idx ) )
    {
      /* Only skip if its unique consumer is actually an XOR node (checked lazily:
       * we still build it if needed, or even simpler: check if any fanout is XOR).
       * Since mockturtle doesn't store fanout pointers by default, we build all
       * non-root XORs lazily via a map of flattened leaves below! */
    }
    (void)idx;
  } );

  /* Collect flattened XOR leaves for every XOR node in topological order */
  std::vector<std::vector<uint32_t>> xor_leaves( N );
  std::vector<bool> xor_parity( N, false );

  topo.foreach_gate( [&]( auto const& n ) {
    uint32_t idx = src.node_to_index( n );
    if ( !src.is_xor( n ) )
      return;

    std::set<uint32_t> leaf_set;
    bool par = false;

    auto toggle_leaf = [&]( uint32_t l_idx ) {
      if ( l_idx == c0_idx )
        return;
      auto it = leaf_set.find( l_idx );
      if ( it != leaf_set.end() )
        leaf_set.erase( it );
      else
        leaf_set.insert( l_idx );
    };

    src.foreach_fanin( n, [&]( auto const& f ) {
      auto cn = src.get_node( f );
      uint32_t cidx = src.node_to_index( cn );
      if ( src.is_complemented( f ) )
        par = !par;

      if ( is_flattenable_xor( cidx ) )
      {
        if ( xor_parity[cidx] )
          par = !par;
        for ( auto l : xor_leaves[cidx] )
          toggle_leaf( l );
      }
      else
      {
        toggle_leaf( cidx );
      }
    } );

    xor_leaves[idx].assign( leaf_set.begin(), leaf_set.end() );
    xor_parity[idx] = par;
  } );

  /* Build destination network lazily on demand */
  auto ensure_built = [&]( auto&& self, uint32_t idx ) -> mockturtle::xag_network::signal {
    if ( built[idx] )
      return sig_map[idx];

    auto n = src.index_to_node( idx );
    if ( src.is_and( n ) )
    {
      std::vector<mockturtle::xag_network::signal> mapped;
      src.foreach_fanin( n, [&]( auto const& f ) {
        auto s = self( self, src.node_to_index( src.get_node( f ) ) );
        mapped.push_back( src.is_complemented( f ) ? !s : s );
      } );
      sig_map[idx] = dst.create_and( mapped[0], mapped[1] );
      built[idx] = true;
      return sig_map[idx];
    }

    /* Guard: if cancellation collapsed a PO-driving XOR down to <=1 leaf (e.g. !PI),
     * keep original 2-input XOR structure so lhrs does not overwrite the PI wire in-place. */
    if ( po_nodes.count( idx ) > 0 && xor_leaves[idx].size() <= 1 )
    {
      std::vector<mockturtle::xag_network::signal> mapped;
      src.foreach_fanin( n, [&]( auto const& f ) {
        auto s = self( self, src.node_to_index( src.get_node( f ) ) );
        mapped.push_back( src.is_complemented( f ) ? !s : s );
      } );
      sig_map[idx] = dst.create_xor( mapped[0], mapped[1] );
      built[idx] = true;
      return sig_map[idx];
    }

    /* XOR root: partition leaves into exclusive ANDs vs others */
    std::vector<uint32_t> excl_ands;
    std::vector<uint32_t> others;
    for ( auto l : xor_leaves[idx] )
    {
      if ( is_exclusive_and( l ) )
        excl_ands.push_back( l );
      else
        others.push_back( l );
    }

    /* Sort exclusive ANDs by ascending ASAP AND-depth so shallowest ANDs fold first */
    std::stable_sort( excl_ands.begin(), excl_ands.end(), [&]( uint32_t a, uint32_t b ) {
      return lvl[a] < lvl[b];
    } );

    /* Optional Pass D: Factor pairs of exclusive ANDs sharing a common input signal:
     * (s_common & s_a) ^ (s_common & s_b) == s_common & (s_a ^ s_b) */
    std::vector<mockturtle::xag_network::signal> and_sigs;
    if ( enable_and_factoring && excl_ands.size() >= 2 )
    {
      std::vector<bool> used( excl_ands.size(), false );
      auto get_and_fanins = [&]( uint32_t a_idx ) {
        std::pair<mockturtle::xag_network::signal, mockturtle::xag_network::signal> res;
        int k = 0;
        src.foreach_fanin( src.index_to_node( a_idx ), [&]( auto const& f ) {
          if ( k == 0 )
            res.first = f;
          else
            res.second = f;
          ++k;
        } );
        return res;
      };

      for ( size_t i = 0; i < excl_ands.size(); ++i )
      {
        if ( used[i] )
          continue;
        auto [fi0, fi1] = get_and_fanins( excl_ands[i] );
        bool factored = false;
        for ( size_t j = i + 1; j < excl_ands.size(); ++j )
        {
          if ( used[j] )
            continue;
          auto [fj0, fj1] = get_and_fanins( excl_ands[j] );
          mockturtle::xag_network::signal common, rem_a, rem_b;
          bool match = false;
          if ( fi0 == fj0 )
          {
            common = fi0; rem_a = fi1; rem_b = fj1; match = true;
          }
          else if ( fi0 == fj1 )
          {
            common = fi0; rem_a = fi1; rem_b = fj0; match = true;
          }
          else if ( fi1 == fj0 )
          {
            common = fi1; rem_a = fi0; rem_b = fj1; match = true;
          }
          else if ( fi1 == fj1 )
          {
            common = fi1; rem_a = fi0; rem_b = fj0; match = true;
          }

          if ( match )
          {
            auto map_s = [&]( mockturtle::xag_network::signal const& f ) {
              auto s = self( self, src.node_to_index( src.get_node( f ) ) );
              return src.is_complemented( f ) ? !s : s;
            };
            auto sc = map_s( common );
            auto sa = map_s( rem_a );
            auto sb = map_s( rem_b );
            and_sigs.push_back( dst.create_and( sc, dst.create_xor( sa, sb ) ) );
            used[i] = true;
            used[j] = true;
            factored = true;
            break;
          }
        }
        if ( !factored )
        {
          and_sigs.push_back( self( self, excl_ands[i] ) );
          used[i] = true;
        }
      }
    }
    else
    {
      for ( auto a : excl_ands )
        and_sigs.push_back( self( self, a ) );
    }

    /* Chain exclusive AND signals FIRST so proposal2 promotes every intermediate XOR */
    mockturtle::xag_network::signal acc = dst.get_constant( false );
    bool has_acc = false;
    for ( auto const& s : and_sigs )
    {
      acc = has_acc ? dst.create_xor( acc, s ) : s;
      has_acc = true;
    }

    /* Then XOR in the remaining (PI / shared) leaves */
    for ( auto o : others )
    {
      auto s = self( self, o );
      acc = has_acc ? dst.create_xor( acc, s ) : s;
      has_acc = true;
    }

    if ( xor_parity[idx] )
      acc = !acc;

    sig_map[idx] = acc;
    built[idx] = true;
    return acc;
  };

  src.foreach_po( [&]( auto const& f ) {
    auto s = ensure_built( ensure_built, src.node_to_index( src.get_node( f ) ) );
    dst.create_po( src.is_complemented( f ) ? !s : s );
  } );

  return mockturtle::cleanup_dangling( dst );
}

} // namespace detail

inline mockturtle::xag_network mbu_aware_xag_rewrite( mockturtle::xag_network const& xag,
                                                      mbu_rewrite_params const& ps = {} )
{
  mockturtle::xag_network cur = mockturtle::cleanup_dangling( xag );
  if ( ps.enable_xor_reassociation )
  {
    cur = detail::reassociate_xor_cones( cur, ps.enable_and_factoring );
  }
  if ( ps.enable_chain_local_order )
  {
    cur = detail::reorder_chain_local( cur );
  }
  return cur;
}

} // namespace caterpillar
