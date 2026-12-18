/*
 author:
 MaSuCcHI (2020年度 学部卒業論文。2026年にLLMと作り直し)
 brief:
 2020年度卒業論文用マッピングアルゴリズム
 「複雑な量子状態の初期化を利用した補助量子ビット削減手法」
 */

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/topo_view.hpp>

#include "mapping_strategy.hpp"
#include "xag_mapping_strategy.hpp"

namespace caterpillar
{

struct proposal2_policy
{
  bool avoid_critical_path{false};
  uint32_t min_slack{0};
  uint32_t max_cone_size{0};
  uint32_t max_cz_pairs{0};
  bool enable_promoted_xor{true};
  bool enable_persistent_xor{true};
  bool enable_early_expand{true};
  bool enable_deg3_ccz_release{false};
  bool deg3_off_critical_only{true};
  std::string schedule_mode{"eager_xor"};
  bool enable_xor_mbu_gatekeeper{false};
  uint32_t min_xor_chain_len{2};
  bool gatekeeper_check_pin_loss{true};
  bool enable_cost_model_fallback{false};
};

class proposal2_mapping_strategy : public mapping_strategy<mockturtle::xag_network>
{
public:
  using xag_network = mockturtle::xag_network;
  using node_t = xag_network::node;
  using steps_xag_t = std::vector<std::pair<node_t, mapping_strategy_action>>;

  explicit proposal2_mapping_strategy( proposal2_policy policy = {} )
      : policy_( std::move( policy ) )
  {}

private:
  /* Representation of one fanin of an AND gate in terms of currently live nodes:
   * value = parity ^ (XOR_{v in nodes} val(v))
   */
  struct linear_repr
  {
    std::vector<uint32_t> nodes;
    bool parity{false};
  };

  /* Representation of an AND gate's two fanins for quadratic phase expansion */
  struct and_repr
  {
    linear_repr left;
    linear_repr right;
  };

  /* One term in the Boolean polynomial stored in a persistent XOR qubit:
   * - is_quadratic == false: linear term val(linear_node)
   * - is_quadratic == true:  quadratic term (left) & (right)
   */
  struct poly_term
  {
    bool is_quadratic{false};
    uint32_t linear_node{0};
    and_repr quad;
  };

  /* Temporary XOR computation that must be undone right after its parent gate */
  struct temp_xor_record
  {
    uint32_t node_idx;
    bool out_of_place;
    uint32_t target_idx;
    std::vector<uint32_t> leaves;
    bool complemented;
  };

  /* Scheduling & folding policy */
  proposal2_policy policy_;
  std::vector<uint32_t> asap_and_depth;
  std::vector<uint32_t> alap_and_dist;
  std::vector<uint32_t> node_slack;
  uint32_t max_and_depth_{0};

  bool is_critical_protected( uint32_t idx ) const
  {
    return policy_.avoid_critical_path && idx < node_slack.size() && node_slack[idx] <= policy_.min_slack;
  }

  /* Network & topological info */
  std::set<uint32_t> driver_set;
  std::set<uint32_t> promoted_xor_set;
  std::vector<bool> in_xor_chain; /* XOR nodes materialized incrementally to release ANDs early */
  std::vector<std::vector<uint32_t>> fi;
  std::vector<bool> fi_parity;
  std::map<uint32_t, std::vector<uint32_t>> anchor_xor_leaves;
  std::map<uint32_t, bool> anchor_xor_parity;

  /* Dynamic liveness & reference-counting state */
  std::set<uint32_t> live_nodes;
  std::set<uint32_t> live_and_nodes;
  std::set<uint32_t> live_xor_nodes;
  std::vector<int> compute_use_count; /* remaining future compute uses of anchor nodes */
  std::vector<int> xor_use_count;     /* remaining future direct uses of non-anchor persistent XOR nodes */
  std::vector<int> pin_count;         /* number of live nodes pinning this node for uncomputation */

  /* For each non-anchor XOR node, remaining unprocessed gate fanins referencing it directly */
  std::map<uint32_t, int> pending_direct_xor_uses;

  /* Uncomputation dependency metadata for live AND and persistent XOR nodes */
  std::map<uint32_t, and_repr> and_fanin_repr;
  std::map<uint32_t, std::set<uint32_t>> and_uncompute_deps;
  std::map<uint32_t, uncompute_xor_node_action> and_cubic_action;
  std::map<uint32_t, std::vector<poly_term>> xor_poly_terms;
  std::set<std::pair<uint32_t, uint32_t>> rejected_expand_pairs;
  std::map<uint32_t, std::set<uint32_t>> xor_uncompute_deps;

  /* Helpers */
  bool is_driver( uint32_t idx ) const
  {
    return driver_set.count( idx ) > 0;
  }

  bool is_promoted_xor( uint32_t idx ) const
  {
    return promoted_xor_set.count( idx ) > 0;
  }

  bool is_live( uint32_t idx ) const
  {
    return live_nodes.count( idx ) > 0;
  }

  template<typename TopoXag>
  bool is_anchor( uint32_t idx, TopoXag const& xag ) const
  {
    auto n = xag.index_to_node( idx );
    return xag.is_constant( n ) || xag.is_pi( n ) || xag.is_and( n ) || is_driver( idx ) || is_promoted_xor( idx );
  }

  template<typename TopoXag>
  bool is_permanent( uint32_t idx, TopoXag const& xag ) const
  {
    auto n = xag.index_to_node( idx );
    return xag.is_constant( n ) || xag.is_pi( n ) || is_driver( idx );
  }

  template<typename TopoXag>
  bool can_uncompute_and( uint32_t idx, TopoXag const& xag ) const
  {
    return live_and_nodes.count( idx ) > 0 &&
           !is_permanent( idx, xag ) &&
           compute_use_count[idx] == 0 &&
           pin_count[idx] == 0;
  }

  bool can_uncompute_xor( uint32_t idx ) const
  {
    if ( live_xor_nodes.count( idx ) == 0 || is_driver( idx ) || pin_count[idx] != 0 )
      return false;
    if ( is_promoted_xor( idx ) )
      return compute_use_count[idx] == 0;
    else
      return xor_use_count[idx] == 0;
  }

  static void toggle_z( std::set<uint32_t>& z_set, uint32_t u )
  {
    auto it = z_set.find( u );
    if ( it != z_set.end() )
      z_set.erase( it );
    else
      z_set.insert( u );
  }

  static void toggle_cz( std::set<std::pair<uint32_t, uint32_t>>& cz_set, uint32_t u, uint32_t v )
  {
    if ( u > v )
      std::swap( u, v );
    auto p = std::make_pair( u, v );
    auto it = cz_set.find( p );
    if ( it != cz_set.end() )
      cz_set.erase( it );
    else
      cz_set.insert( p );
  }

  static void toggle_cz_safe( std::set<std::pair<uint32_t, uint32_t>>& cz_set,
                              std::set<uint32_t>& z_set,
                              uint32_t u, uint32_t v )
  {
    if ( u == v )
      toggle_z( z_set, u );
    else
      toggle_cz( cz_set, u, v );
  }

  static void toggle_ccz_safe( std::set<std::array<uint32_t, 3>>& ccz_set,
                               std::set<std::pair<uint32_t, uint32_t>>& cz_set,
                               std::set<uint32_t>& z_set,
                               uint32_t u, uint32_t v, uint32_t w )
  {
    std::array<uint32_t, 3> tri{u, v, w};
    std::sort( tri.begin(), tri.end() );
    if ( tri[0] == tri[1] && tri[1] == tri[2] )
    {
      toggle_z( z_set, tri[0] );
      return;
    }
    if ( tri[0] == tri[1] )
    {
      toggle_cz( cz_set, tri[0], tri[2] );
      return;
    }
    if ( tri[1] == tri[2] )
    {
      toggle_cz( cz_set, tri[0], tri[1] );
      return;
    }
    auto it = ccz_set.find( tri );
    if ( it != ccz_set.end() )
      ccz_set.erase( it );
    else
      ccz_set.insert( tri );
  }

  uint32_t count_cz_pairs( std::vector<poly_term> const& terms ) const
  {
    std::set<std::pair<uint32_t, uint32_t>> cz_set;
    for ( auto const& term : terms )
    {
      if ( !term.is_quadratic )
        continue;
      auto const& A = term.quad.left.nodes;
      auto const& B = term.quad.right.nodes;
      for ( auto a : A )
      {
        for ( auto b : B )
        {
          if ( a != b )
            toggle_cz( cz_set, a, b );
        }
      }
    }
    return static_cast<uint32_t>( cz_set.size() );
  }

  uncompute_xor_node_action build_xor_uncompute_action( uint32_t x_idx ) const
  {
    std::set<uint32_t> z_set;
    std::set<std::pair<uint32_t, uint32_t>> cz_set;

    auto const& terms = xor_poly_terms.at( x_idx );
    for ( auto const& term : terms )
    {
      if ( !term.is_quadratic )
      {
        toggle_z( z_set, term.linear_node );
      }
      else
      {
        auto const& A = term.quad.left.nodes;
        bool p0 = term.quad.left.parity;
        auto const& B = term.quad.right.nodes;
        bool p1 = term.quad.right.parity;

        if ( p1 )
        {
          for ( auto a : A )
            toggle_z( z_set, a );
        }
        if ( p0 )
        {
          for ( auto b : B )
            toggle_z( z_set, b );
        }
        for ( auto a : A )
        {
          for ( auto b : B )
          {
            if ( a == b )
              toggle_z( z_set, a );
            else
              toggle_cz( cz_set, a, b );
          }
        }
      }
    }

    uncompute_xor_node_action act;
    act.target = x_idx;
    act.z_nodes.assign( z_set.begin(), z_set.end() );
    act.cz_nodes.assign( cz_set.begin(), cz_set.end() );
    return act;
  }

  void set_xor_deps( uint32_t x_idx, std::set<uint32_t> const& new_deps )
  {
    auto& old_deps = xor_uncompute_deps[x_idx];
    for ( auto d : old_deps )
    {
      if ( new_deps.count( d ) == 0 )
        pin_count[d]--;
    }
    for ( auto d : new_deps )
    {
      if ( old_deps.count( d ) == 0 )
        pin_count[d]++;
    }
    old_deps = new_deps;
  }

  void clear_xor_deps( uint32_t x_idx )
  {
    auto it = xor_uncompute_deps.find( x_idx );
    if ( it != xor_uncompute_deps.end() )
    {
      for ( auto d : it->second )
        pin_count[d]--;
      xor_uncompute_deps.erase( it );
    }
  }

  void set_and_deps( uint32_t a_idx, std::set<uint32_t> const& new_deps )
  {
    auto& old_deps = and_uncompute_deps[a_idx];
    for ( auto d : old_deps )
    {
      if ( new_deps.count( d ) == 0 )
        pin_count[d]--;
    }
    for ( auto d : new_deps )
    {
      if ( old_deps.count( d ) == 0 )
        pin_count[d]++;
    }
    old_deps = new_deps;
  }

  void clear_and_deps( uint32_t a_idx )
  {
    auto it = and_uncompute_deps.find( a_idx );
    if ( it != and_uncompute_deps.end() )
    {
      for ( auto d : it->second )
        pin_count[d]--;
      and_uncompute_deps.erase( it );
    }
  }

  static std::set<uint32_t> collect_deps_from_terms( std::vector<poly_term> const& terms )
  {
    std::set<uint32_t> deps;
    for ( auto const& term : terms )
    {
      if ( !term.is_quadratic )
      {
        deps.insert( term.linear_node );
      }
      else
      {
        for ( auto a : term.quad.left.nodes )
          deps.insert( a );
        for ( auto b : term.quad.right.nodes )
          deps.insert( b );
      }
    }
    return deps;
  }

  /* Prepare a pair of temporary (non-live) fanin XOR cones without target collision.
   * Supports subset inclusion (fi[u0] subset of fi[u1] or vice versa) just like
   * xag_mapping_strategy::get_cones so no extra temporary ancilla is wasted.
   */
  void prepare_temp_xor_pair( bool need0, uint32_t u0,
                              bool need1, uint32_t u1,
                              std::vector<temp_xor_record>& temp_recs )
  {
    auto emit_temp = [&]( uint32_t u, std::vector<uint32_t> const& leaves, bool comp,
                          std::vector<uint32_t> const& avoid_targets ) {
      if ( leaves.empty() )
      {
        steps().push_back( {u, compute_action{leaves, std::nullopt, comp}} );
        temp_recs.push_back( {u, true, 0, leaves, comp} );
        return;
      }

      bool found = false;
      uint32_t chosen_target = 0;
      for ( auto l : leaves )
      {
        if ( std::find( avoid_targets.begin(), avoid_targets.end(), l ) == avoid_targets.end() )
        {
          chosen_target = l;
          found = true;
          break;
        }
      }

      if ( found )
      {
        steps().push_back( {u, compute_inplace_action{chosen_target, leaves, comp}} );
        temp_recs.push_back( {u, false, chosen_target, leaves, comp} );
      }
      else
      {
        steps().push_back( {u, compute_action{leaves, std::nullopt, comp}} );
        temp_recs.push_back( {u, true, 0, leaves, comp} );
      }
    };

    if ( need0 && !need1 )
    {
      emit_temp( u0, fi[u0], fi_parity[u0], {u1} );
    }
    else if ( !need0 && need1 )
    {
      emit_temp( u1, fi[u1], fi_parity[u1], {u0} );
    }
    else if ( need0 && need1 )
    {
      if ( u0 == u1 )
      {
        emit_temp( u0, fi[u0], fi_parity[u0], {} );
      }
      else if ( !fi[u0].empty() && !fi[u1].empty() && is_included( fi[u0], fi[u1] ) && fi[u0].size() < fi[u1].size() )
      {
        emit_temp( u0, fi[u0], fi_parity[u0], {} );
        std::vector<uint32_t> diff_leaves;
        std::set_difference( fi[u1].begin(), fi[u1].end(),
                             fi[u0].begin(), fi[u0].end(),
                             std::back_inserter( diff_leaves ) );
        uint32_t t1 = diff_leaves[0];
        diff_leaves.push_back( u0 );
        bool comp1 = fi_parity[u1] ^ fi_parity[u0];
        steps().push_back( {u1, compute_inplace_action{t1, diff_leaves, comp1}} );
        temp_recs.push_back( {u1, false, t1, diff_leaves, comp1} );
      }
      else if ( !fi[u0].empty() && !fi[u1].empty() && is_included( fi[u1], fi[u0] ) && fi[u1].size() < fi[u0].size() )
      {
        emit_temp( u1, fi[u1], fi_parity[u1], {} );
        std::vector<uint32_t> diff_leaves;
        std::set_difference( fi[u0].begin(), fi[u0].end(),
                             fi[u1].begin(), fi[u1].end(),
                             std::back_inserter( diff_leaves ) );
        uint32_t t0 = diff_leaves[0];
        diff_leaves.push_back( u1 );
        bool comp0 = fi_parity[u0] ^ fi_parity[u1];
        steps().push_back( {u0, compute_inplace_action{t0, diff_leaves, comp0}} );
        temp_recs.push_back( {u0, false, t0, diff_leaves, comp0} );
      }
      else
      {
        emit_temp( u0, fi[u0], fi_parity[u0], fi[u1] );
        std::vector<uint32_t> avoid1;
        if ( !temp_recs.back().out_of_place )
          avoid1.push_back( temp_recs.back().target_idx );
        emit_temp( u1, fi[u1], fi_parity[u1], avoid1 );
      }
    }
  }

  void undo_temp_xors( std::vector<temp_xor_record> const& temp_recs )
  {
    for ( auto it = temp_recs.rbegin(); it != temp_recs.rend(); ++it )
    {
      if ( it->out_of_place )
      {
        steps().push_back( {it->node_idx, uncompute_action{it->leaves, std::nullopt, it->complemented}} );
      }
      else
      {
        steps().push_back( {it->node_idx, uncompute_inplace_action{it->target_idx, it->leaves, it->complemented}} );
      }
    }
  }

  /* Uncompute a live AND node using 0T MBU or local degree-3 CCZ MBU */
  template<typename TopoXag>
  void do_uncompute_and( uint32_t a_idx, TopoXag const& xag )
  {
    assert( can_uncompute_and( a_idx, xag ) );

    if ( auto cit = and_cubic_action.find( a_idx ); cit != and_cubic_action.end() )
    {
      steps().push_back( {a_idx, cit->second} );
      live_nodes.erase( a_idx );
      live_and_nodes.erase( a_idx );
      clear_and_deps( a_idx );
      and_fanin_repr.erase( a_idx );
      and_cubic_action.erase( cit );
      return;
    }

    auto a_node = xag.index_to_node( a_idx );
    std::vector<uint32_t> fanin_idx;
    xag.foreach_fanin( a_node, [&]( auto s ) {
      fanin_idx.push_back( xag.node_to_index( xag.get_node( s ) ) );
    } );
    assert( fanin_idx.size() == 2 );

    uint32_t u0 = fanin_idx[0];
    uint32_t u1 = fanin_idx[1];
    bool need0 = !is_live( u0 );
    bool need1 = !is_live( u1 );

    std::vector<temp_xor_record> temp_recs;
    prepare_temp_xor_pair( need0, u0, need1, u1, temp_recs );

    steps().push_back( {a_idx, uncompute_action{}} );

    undo_temp_xors( temp_recs );

    live_nodes.erase( a_idx );
    live_and_nodes.erase( a_idx );
    clear_and_deps( a_idx );
    and_fanin_repr.erase( a_idx );
  }

  /* Uncompute a live persistent XOR node using proposed 0T measurement-based uncomputation */
  void do_uncompute_xor( uint32_t x_idx )
  {
    assert( can_uncompute_xor( x_idx ) );

    auto act = build_xor_uncompute_action( x_idx );
    steps().push_back( {x_idx, act} );

    live_nodes.erase( x_idx );
    live_xor_nodes.erase( x_idx );
    clear_xor_deps( x_idx );
    xor_poly_terms.erase( x_idx );
  }

  /* Expand a linear AND or persistent XOR leaf inside `x_idx` into quadratic/lower terms,
   * allowing that leaf to be immediately uncomputed and its ancilla qubit freed. */
  template<typename TopoXag>
  bool try_expand_leaf_in_xor( uint32_t x_idx, TopoXag const& xag )
  {
    if ( !policy_.enable_early_expand )
      return false;
    if ( policy_.enable_xor_mbu_gatekeeper && x_idx < in_xor_chain.size() && !in_xor_chain[x_idx] )
      return false;

    auto& terms = xor_poly_terms[x_idx];
    for ( size_t i = 0; i < terms.size(); ++i )
    {
      if ( terms[i].is_quadratic )
        continue;

      uint32_t l_idx = terms[i].linear_node;
      if ( is_critical_protected( l_idx ) )
        continue;
      if ( policy_.enable_xor_mbu_gatekeeper && causes_intermediate_pin_loss( l_idx, xag ) )
        continue;
      if ( rejected_expand_pairs.count( {x_idx, l_idx} ) > 0 )
        continue;

      /* Case 1: linear leaf is a live AND node pinned ONLY by `x_idx` */
      if ( live_and_nodes.count( l_idx ) > 0 &&
           and_cubic_action.count( l_idx ) == 0 &&
           !is_permanent( l_idx, xag ) &&
           compute_use_count[l_idx] == 0 &&
           pin_count[l_idx] == 1 &&
           xor_uncompute_deps[x_idx].count( l_idx ) > 0 )
      {
        auto candidate_terms = terms;
        candidate_terms[i].is_quadratic = true;
        candidate_terms[i].quad = and_fanin_repr.at( l_idx );
        candidate_terms[i].linear_node = 0;

        if ( policy_.max_cone_size > 0 && candidate_terms.size() > policy_.max_cone_size )
          continue;
        if ( policy_.max_cz_pairs > 0 && count_cz_pairs( candidate_terms ) > policy_.max_cz_pairs )
        {
          rejected_expand_pairs.insert( {x_idx, l_idx} );
          continue;
        }
        auto new_deps = collect_deps_from_terms( candidate_terms );
        if ( new_deps.count( l_idx ) == 0 )
        {
          terms = std::move( candidate_terms );
          for ( auto it = rejected_expand_pairs.lower_bound( {x_idx, 0u} );
                it != rejected_expand_pairs.end() && it->first == x_idx; )
            it = rejected_expand_pairs.erase( it );
          set_xor_deps( x_idx, new_deps );
          do_uncompute_and( l_idx, xag );
          return true;
        }
      }

      /* Case 2: linear leaf is another live persistent XOR node pinned ONLY by `x_idx` */
      if ( live_xor_nodes.count( l_idx ) > 0 &&
           !is_driver( l_idx ) &&
           ( is_promoted_xor( l_idx ) ? compute_use_count[l_idx] == 0 : xor_use_count[l_idx] == 0 ) &&
           pin_count[l_idx] == 1 &&
           xor_uncompute_deps[x_idx].count( l_idx ) > 0 )
      {
        auto candidate_terms = terms;
        auto sub_terms = xor_poly_terms.at( l_idx );
        candidate_terms.erase( candidate_terms.begin() + static_cast<std::ptrdiff_t>( i ) );
        candidate_terms.insert( candidate_terms.end(), sub_terms.begin(), sub_terms.end() );

        if ( policy_.max_cone_size > 0 && candidate_terms.size() > policy_.max_cone_size )
          continue;
        if ( policy_.max_cz_pairs > 0 && count_cz_pairs( candidate_terms ) > policy_.max_cz_pairs )
        {
          rejected_expand_pairs.insert( {x_idx, l_idx} );
          continue;
        }
        auto new_deps = collect_deps_from_terms( candidate_terms );
        if ( new_deps.count( l_idx ) == 0 )
        {
          terms = std::move( candidate_terms );
          for ( auto it = rejected_expand_pairs.lower_bound( {x_idx, 0u} );
                it != rejected_expand_pairs.end() && it->first == x_idx; )
            it = rejected_expand_pairs.erase( it );
          set_xor_deps( x_idx, new_deps );
          do_uncompute_xor( l_idx );
          return true;
        }
      }
    }
    return false;
  }

  /* Cascade uncomputation of all unreferenced AND and persistent XOR nodes */
  template<typename TopoXag>
  void cascade_uncompute( TopoXag const& xag )
  {
    bool progress = true;
    while ( progress )
    {
      progress = false;

      /* 1. Uncompute any unreferenced live AND nodes */
      for ( auto it = live_and_nodes.begin(); it != live_and_nodes.end(); )
      {
        uint32_t a_idx = *it;
        if ( can_uncompute_and( a_idx, xag ) )
        {
          do_uncompute_and( a_idx, xag );
          progress = true;
          break;
        }
        else
        {
          ++it;
        }
      }
      if ( progress )
        continue;

      /* 2. Uncompute any unreferenced persistent XOR nodes */
      for ( auto it = live_xor_nodes.begin(); it != live_xor_nodes.end(); )
      {
        uint32_t x_idx = *it;
        if ( can_uncompute_xor( x_idx ) )
        {
          do_uncompute_xor( x_idx );
          progress = true;
          break;
        }
        else
        {
          ++it;
        }
      }
      if ( progress )
        continue;

      /* 3. Early-release AND / XOR leaves inside persistent XOR nodes (Fig. 4.3 / 4.10) */
      for ( auto x_idx : live_xor_nodes )
      {
        if ( try_expand_leaf_in_xor( x_idx, xag ) )
        {
          progress = true;
          break;
        }
      }
      if ( progress )
        continue;

      /* 4. Optional local degree-3 CCZ early-release for direct AND->AND chains (m=1) */
      if ( policy_.enable_deg3_ccz_release )
      {
        for ( auto b_idx : live_and_nodes )
        {
          if ( try_expand_parent_in_and( b_idx, xag ) )
          {
            progress = true;
            break;
          }
        }
      }
    }
  }

  /* Early-release a parent AND `a` feeding directly into child AND `b = (a ^ p_a) & (w ^ p_w)`
   * by converting `b`'s future uncomputation to a single degree-3 CCZ phase correction (m=1). */
  template<typename TopoXag>
  bool try_expand_parent_in_and( uint32_t b_idx, TopoXag const& xag )
  {
    if ( and_cubic_action.count( b_idx ) > 0 )
      return false;
    if ( is_permanent( b_idx, xag ) )
      return false;
    if ( policy_.deg3_off_critical_only && b_idx < node_slack.size() && node_slack[b_idx] <= policy_.min_slack )
      return false;
    auto rit = and_fanin_repr.find( b_idx );
    if ( rit == and_fanin_repr.end() )
      return false;

    auto const& brepr = rit->second;
    if ( brepr.left.nodes.size() != 1 || brepr.right.nodes.size() != 1 )
      return false;

    for ( int side = 0; side < 2; ++side )
    {
      uint32_t a_idx = ( side == 0 ) ? brepr.left.nodes[0] : brepr.right.nodes[0];
      bool p_a = ( side == 0 ) ? brepr.left.parity : brepr.right.parity;
      uint32_t w_idx = ( side == 0 ) ? brepr.right.nodes[0] : brepr.left.nodes[0];
      bool p_w = ( side == 0 ) ? brepr.right.parity : brepr.left.parity;

      if ( a_idx == w_idx )
        continue;
      if ( live_and_nodes.count( a_idx ) == 0 )
        continue;
      /* Prevent degree >= 4 chaining */
      if ( and_cubic_action.count( a_idx ) > 0 )
        continue;
      if ( is_permanent( a_idx, xag ) )
        continue;
      if ( compute_use_count[a_idx] != 0 || pin_count[a_idx] != 1 )
        continue;
      if ( and_uncompute_deps[b_idx].count( a_idx ) == 0 )
        continue;

      auto arit = and_fanin_repr.find( a_idx );
      if ( arit == and_fanin_repr.end() )
        continue;
      auto const& arepr = arit->second;
      /* Require strict m=1 single CCZ term: a = (u ^ p_u) & (v ^ p_v) */
      if ( arepr.left.nodes.size() != 1 || arepr.right.nodes.size() != 1 )
        continue;

      uint32_t u_idx = arepr.left.nodes[0];
      bool p_u = arepr.left.parity;
      uint32_t v_idx = arepr.right.nodes[0];
      bool p_v = arepr.right.parity;

      if ( u_idx == a_idx || v_idx == a_idx )
        continue;
      if ( !is_live( u_idx ) || !is_live( v_idx ) || !is_live( w_idx ) )
        continue;

      /* Expand b = ((u ^ p_u)(v ^ p_v) ^ p_a)(w ^ p_w) over F_2 */
      std::set<uint32_t> z_set;
      std::set<std::pair<uint32_t, uint32_t>> cz_set;
      std::set<std::array<uint32_t, 3>> ccz_set;

      toggle_ccz_safe( ccz_set, cz_set, z_set, u_idx, v_idx, w_idx );
      if ( p_w )
        toggle_cz_safe( cz_set, z_set, u_idx, v_idx );
      if ( p_v )
        toggle_cz_safe( cz_set, z_set, u_idx, w_idx );
      if ( p_u )
        toggle_cz_safe( cz_set, z_set, v_idx, w_idx );
      if ( p_v && p_w )
        toggle_z( z_set, u_idx );
      if ( p_u && p_w )
        toggle_z( z_set, v_idx );
      if ( ( p_u && p_v ) ^ p_a )
        toggle_z( z_set, w_idx );

      std::set<uint32_t> new_deps;
      for ( auto z : z_set )
        new_deps.insert( z );
      for ( auto const& [x, y] : cz_set )
      {
        new_deps.insert( x );
        new_deps.insert( y );
      }
      for ( auto const& tri : ccz_set )
      {
        new_deps.insert( tri[0] );
        new_deps.insert( tri[1] );
        new_deps.insert( tri[2] );
      }
      if ( new_deps.count( a_idx ) > 0 )
        continue;

      uncompute_xor_node_action act;
      act.target = b_idx;
      act.z_nodes.assign( z_set.begin(), z_set.end() );
      act.cz_nodes.assign( cz_set.begin(), cz_set.end() );
      act.ccz_nodes.assign( ccz_set.begin(), ccz_set.end() );

      and_cubic_action[b_idx] = std::move( act );
      set_and_deps( b_idx, new_deps );
      do_uncompute_and( a_idx, xag );
      return true;
    }
    return false;
  }

  /* Pick the best consumable target from `leaves` (preferring an existing persistent XOR
   * accumulator, then a live non-permanent AND node) whose remaining compute uses equal
   * `expected_uses` and which has no external pins or sibling conflicts. */
  bool and_cz_exceeds( uint32_t l, uint32_t limit ) const
  {
    auto it = and_fanin_repr.find( l );
    if ( it == and_fanin_repr.end() )
      return false;
    auto const& A = it->second.left.nodes;
    auto const& B = it->second.right.nodes;
    /* Lower bound on distinct pairs {a,b} (a!=b): even if A==B, pairs = |A|*(|A|-1)/2.
     * Fast check: if min(|A|,|B|)==0 -> 0; if |A|*|B| <= limit -> safe without allocating. */
    size_t prod = A.size() * B.size();
    if ( prod <= limit )
      return false;
    std::set<std::pair<uint32_t, uint32_t>> cz_set;
    for ( auto a : A )
    {
      for ( auto b : B )
      {
        if ( a != b )
          toggle_cz( cz_set, a, b );
      }
    }
    return cz_set.size() > limit;
  }

  template<typename TopoXag>
  bool causes_intermediate_pin_loss( uint32_t target, TopoXag const& xag ) const
  {
    if ( !policy_.enable_xor_mbu_gatekeeper || !policy_.gatekeeper_check_pin_loss )
      return false;
    auto check_deps = [&]( std::set<uint32_t> const& deps ) -> bool {
      for ( auto d : deps )
      {
        if ( !is_permanent( d, xag ) &&
             compute_use_count[d] == 0 &&
             pin_count[d] == 1 &&
             ( !in_xor_chain.empty() && !in_xor_chain[d] ) )
        {
          return true;
        }
      }
      return false;
    };
    if ( live_xor_nodes.count( target ) > 0 )
    {
      auto it = xor_uncompute_deps.find( target );
      if ( it != xor_uncompute_deps.end() && check_deps( it->second ) )
        return true;
    }
    else if ( live_and_nodes.count( target ) > 0 )
    {
      auto it = and_uncompute_deps.find( target );
      if ( it != and_uncompute_deps.end() && check_deps( it->second ) )
        return true;
    }
    return false;
  }

  template<typename TopoXag>
  uint32_t pick_consumable_target( std::vector<uint32_t> const& leaves,
                                   int expected_uses,
                                   std::set<uint32_t> const& forbidden_targets,
                                   TopoXag const& xag,
                                   bool enforce_cz_budget = true ) const
  {
    /* First preference: a live promoted/persistent XOR node (accumulates chain on 1 qubit) */
    for ( auto l : leaves )
    {
      if ( live_xor_nodes.count( l ) > 0 &&
           !is_driver( l ) &&
           pin_count[l] == 0 &&
           forbidden_targets.count( l ) == 0 &&
           compute_use_count[l] == expected_uses )
      {
        if ( enforce_cz_budget && policy_.max_cz_pairs > 0 &&
             count_cz_pairs( xor_poly_terms.at( l ) ) > policy_.max_cz_pairs )
          continue;
        if ( enforce_cz_budget && causes_intermediate_pin_loss( l, xag ) )
          continue;
        return l;
      }
    }
    /* Second preference: a live non-permanent AND node */
    for ( auto l : leaves )
    {
      if ( live_and_nodes.count( l ) > 0 &&
           and_cubic_action.count( l ) == 0 &&
           !is_permanent( l, xag ) &&
           pin_count[l] == 0 &&
           forbidden_targets.count( l ) == 0 &&
           compute_use_count[l] == expected_uses )
      {
        if ( enforce_cz_budget && policy_.max_cz_pairs > 0 &&
             and_cz_exceeds( l, policy_.max_cz_pairs ) )
          continue;
        if ( enforce_cz_budget && causes_intermediate_pin_loss( l, xag ) )
          continue;
        return l;
      }
    }
    return UINT32_MAX;
  }

  /* Materialize a persistent XOR node `u_idx` by overwriting `chosen_target` in-place
   * and building its polynomial representation. */
  template<typename TopoXag>
  void materialize_xor_onto_target( uint32_t u_idx,
                                    uint32_t chosen_target,
                                    std::vector<uint32_t> const& leaves,
                                    bool par,
                                    TopoXag const& xag )
  {
    steps().push_back( {u_idx, compute_inplace_action{chosen_target, leaves, par}} );

    std::vector<poly_term> terms;
    bool target_was_xor = ( live_xor_nodes.count( chosen_target ) > 0 );

    for ( auto l : leaves )
    {
      if ( l == chosen_target )
      {
        if ( target_was_xor )
        {
          auto const& prev_terms = xor_poly_terms.at( chosen_target );
          terms.insert( terms.end(), prev_terms.begin(), prev_terms.end() );
        }
        else
        {
          poly_term pt;
          pt.is_quadratic = true;
          pt.quad = and_fanin_repr.at( chosen_target );
          terms.push_back( std::move( pt ) );
        }
      }
      else
      {
        poly_term pt;
        pt.is_quadratic = false;
        pt.linear_node = l;
        terms.push_back( pt );
      }
    }

    live_nodes.insert( u_idx );
    live_xor_nodes.insert( u_idx );
    xor_poly_terms[u_idx] = std::move( terms );
    auto new_deps = collect_deps_from_terms( xor_poly_terms[u_idx] );
    set_xor_deps( u_idx, new_deps );

    live_nodes.erase( chosen_target );
    if ( target_was_xor )
    {
      live_xor_nodes.erase( chosen_target );
      clear_xor_deps( chosen_target );
      xor_poly_terms.erase( chosen_target );
    }
    else
    {
      live_and_nodes.erase( chosen_target );
      clear_and_deps( chosen_target );
      and_fanin_repr.erase( chosen_target );
    }

    /* Immediately early-release any other AND/XOR leaves of `u_idx` that are now unreferenced */
    cascade_uncompute( xag );
  }

  /* Try to materialize a non-anchor XOR node `u_idx` as a persistent XOR node. */
  template<typename TopoXag>
  bool try_materialize_persistent_xor( uint32_t u_idx,
                                       std::set<uint32_t> const& forbidden_targets,
                                       TopoXag const& xag )
  {
    if ( !policy_.enable_persistent_xor || is_critical_protected( u_idx ) )
      return false;
    if ( policy_.enable_xor_mbu_gatekeeper && u_idx < in_xor_chain.size() && !in_xor_chain[u_idx] )
      return false;

    auto const& leaves = fi[u_idx];
    if ( leaves.size() < 2 )
      return false;
    if ( policy_.max_cone_size > 0 && leaves.size() > policy_.max_cone_size )
      return false;

    int direct_uses = pending_direct_xor_uses[u_idx];
    if ( direct_uses <= 0 )
      return false;

    uint32_t chosen_target = pick_consumable_target( leaves, direct_uses, forbidden_targets, xag );
    if ( chosen_target == UINT32_MAX )
      return false;

    /* Transfer future direct uses of `u_idx` from its leaves to `u_idx` itself */
    for ( auto l : leaves )
    {
      compute_use_count[l] -= direct_uses;
      assert( compute_use_count[l] >= 0 );
    }
    xor_use_count[u_idx] += direct_uses;
    pending_direct_xor_uses[u_idx] = 0;

    materialize_xor_onto_target( u_idx, chosen_target, leaves, fi_parity[u_idx], xag );
    return true;
  }

  /* Build a priority topological order of all gates that eagerly schedules ready
   * promoted XOR nodes (and XOR output drivers) before allocating new AND ancillae. */
  template<typename TopoXag>
  std::vector<uint32_t> build_priority_schedule( TopoXag const& xag ) const
  {
    const uint32_t N = xag.size();
    std::vector<int> indeg( N, 0 );
    std::vector<std::vector<uint32_t>> adj( N );

    xag.foreach_gate( [&]( auto n ) {
      uint32_t idx = xag.node_to_index( n );
      std::set<uint32_t> parents;
      xag.foreach_fanin( n, [&]( auto s ) {
        auto cn = xag.get_node( s );
        if ( !xag.is_pi( cn ) && !xag.is_constant( cn ) )
        {
          parents.insert( xag.node_to_index( cn ) );
        }
      } );
      indeg[idx] = static_cast<int>( parents.size() );
      for ( auto p : parents )
      {
        adj[p].push_back( idx );
      }
    } );

    /* Record original topo_view order to preserve locality */
    std::vector<uint32_t> topo_pos( N, 0 );
    uint32_t pos_counter = 0;
    xag.foreach_gate( [&]( auto n ) {
      topo_pos[xag.node_to_index( n )] = pos_counter++;
    } );

    /* Priority tuple (primary, secondary, topo_pos, node_idx) driven by policy_.schedule_mode */
    auto make_key = [&]( uint32_t idx ) -> std::tuple<uint32_t, uint32_t, uint32_t, uint32_t> {
      uint32_t px = is_promoted_xor( idx ) ? 0u : 1u;
      if ( policy_.schedule_mode == "preserve_eager" )
      {
        return {0u, 0u, topo_pos[idx], idx};
      }
      else if ( policy_.schedule_mode == "asap_level" )
      {
        return {asap_and_depth[idx], px, topo_pos[idx], idx};
      }
      else if ( policy_.schedule_mode == "critical_first" )
      {
        return {px, node_slack[idx], topo_pos[idx], idx};
      }
      return {px, 0u, topo_pos[idx], idx};
    };

    using pq_elem = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>;
    std::priority_queue<pq_elem, std::vector<pq_elem>, std::greater<pq_elem>> pq;

    xag.foreach_gate( [&]( auto n ) {
      uint32_t idx = xag.node_to_index( n );
      if ( indeg[idx] == 0 )
        pq.push( make_key( idx ) );
    } );

    std::vector<uint32_t> order;
    while ( !pq.empty() )
    {
      auto [k0, k1, tpos, u] = pq.top();
      pq.pop();
      (void)k0;
      (void)k1;
      (void)tpos;
      order.push_back( u );
      for ( auto v : adj[u] )
      {
        if ( --indeg[v] == 0 )
          pq.push( make_key( v ) );
      }
    }
    return order;
  }

public:
  bool compute_steps( xag_network const& ntk ) override
  {
    mockturtle::topo_view xag{ntk};

    /* Reset state */
    steps().clear();
    driver_set.clear();
    promoted_xor_set.clear();
    live_nodes.clear();
    live_and_nodes.clear();
    live_xor_nodes.clear();
    pending_direct_xor_uses.clear();
    and_fanin_repr.clear();
    and_uncompute_deps.clear();
    and_cubic_action.clear();
    xor_poly_terms.clear();
    rejected_expand_pairs.clear();
    xor_uncompute_deps.clear();
    anchor_xor_leaves.clear();
    anchor_xor_parity.clear();

    const uint32_t N = xag.size();
    fi.assign( N, {} );
    fi_parity.assign( N, false );
    compute_use_count.assign( N, 0 );
    xor_use_count.assign( N, 0 );
    pin_count.assign( N, 0 );

    /* Identify output drivers */
    auto drivers_vec = detail::get_outputs( xag );
    for ( auto d : drivers_vec )
    {
      driver_set.insert( xag.node_to_index( d ) );
    }

    /* Compute ASAP AND-depth, ALAP distance-to-PO, and critical-path slack */
    asap_and_depth.assign( N, 0u );
    alap_and_dist.assign( N, 0u );
    node_slack.assign( N, 0u );
    std::vector<uint32_t> topo_gates;
    xag.foreach_gate( [&]( auto n ) {
      uint32_t idx = xag.node_to_index( n );
      topo_gates.push_back( idx );
      uint32_t mx = 0u;
      xag.foreach_fanin( n, [&]( auto s ) {
        mx = std::max( mx, asap_and_depth[xag.node_to_index( xag.get_node( s ) )] );
      } );
      asap_and_depth[idx] = mx + ( xag.is_and( n ) ? 1u : 0u );
    } );

    max_and_depth_ = 0u;
    for ( auto d_idx : driver_set )
      max_and_depth_ = std::max( max_and_depth_, asap_and_depth[d_idx] );

    for ( auto it = topo_gates.rbegin(); it != topo_gates.rend(); ++it )
    {
      uint32_t idx = *it;
      auto n = xag.index_to_node( idx );
      uint32_t step = xag.is_and( n ) ? 1u : 0u;
      xag.foreach_fanin( n, [&]( auto s ) {
        uint32_t cidx = xag.node_to_index( xag.get_node( s ) );
        alap_and_dist[cidx] = std::max( alap_and_dist[cidx], alap_and_dist[idx] + step );
      } );
    }

    for ( uint32_t i = 0; i < N; ++i )
    {
      uint32_t path_len = asap_and_depth[i] + alap_and_dist[i];
      node_slack[i] = ( max_and_depth_ >= path_len ) ? ( max_and_depth_ - path_len ) : 0u;
    }

    /* Compute bidirectional XOR-of-ANDs chain membership for gatekeeper filtering */
    in_xor_chain.assign( N, false );
    {
      std::vector<uint32_t> chain_up( N, 0u );
      std::vector<uint32_t> chain_down( N, 0u );
      std::vector<uint32_t> topo_nodes;
      topo_nodes.reserve( N );
      xag.foreach_gate( [&]( auto n ) {
        uint32_t idx = xag.node_to_index( n );
        topo_nodes.push_back( idx );
        uint32_t best_c = 0u;
        xag.foreach_fanin( n, [&]( auto s ) {
          auto cn = xag.get_node( s );
          uint32_t cidx = xag.node_to_index( cn );
          if ( !xag.is_pi( cn ) && !xag.is_constant( cn ) && !is_driver( cidx ) && xag.fanout_size( cn ) == 1 )
          {
            best_c = std::max( best_c, chain_up[cidx] );
          }
        } );
        chain_up[idx] = xag.is_xor( n ) ? ( best_c + 1u ) : best_c;
      } );
      for ( auto it = topo_nodes.rbegin(); it != topo_nodes.rend(); ++it )
      {
        uint32_t idx = *it;
        auto n = xag.index_to_node( idx );
        if ( xag.is_pi( n ) || xag.is_constant( n ) || is_driver( idx ) || xag.fanout_size( n ) != 1 )
          continue;
        uint32_t add = xag.is_xor( n ) ? 1u : 0u;
        xag.foreach_fanin( n, [&]( auto s ) {
          uint32_t cidx = xag.node_to_index( xag.get_node( s ) );
          chain_down[cidx] = std::max( chain_down[cidx], chain_down[idx] + add );
        } );
      }
      for ( uint32_t i = 0; i < N; ++i )
      {
        if ( chain_up[i] + chain_down[i] >= policy_.min_xor_chain_len )
          in_xor_chain[i] = true;
      }
    }

    /* Identify intermediate XOR nodes that combine exclusively-owned AND/promoted-XOR children
     * (enables incremental XOR accumulation so chains like a1 ^ a2 ^ a3 use only 2 ancillae). */
    std::vector<uint32_t> promoted_chain_size( N, 1u );
    if ( policy_.enable_promoted_xor )
    {
      xag.foreach_gate( [&]( auto n ) {
        uint32_t idx = xag.node_to_index( n );
        if ( !xag.is_xor( n ) || is_driver( idx ) )
          return;
        if ( is_critical_protected( idx ) )
          return;

        int exclusive_non_perm_count = 0;
        bool all_children_non_perm_anchor = true;
        uint32_t combined_size = 0u;
        xag.foreach_fanin( n, [&]( auto s ) {
          auto cn = xag.get_node( s );
          uint32_t cidx = xag.node_to_index( cn );
          bool is_non_perm_and_or_pxor = ( xag.is_and( cn ) || is_promoted_xor( cidx ) ) && !is_driver( cidx );
          if ( !is_non_perm_and_or_pxor )
          {
            all_children_non_perm_anchor = false;
          }
          if ( is_non_perm_and_or_pxor && xag.fanout_size( cn ) == 1 )
          {
            exclusive_non_perm_count++;
          }
          combined_size += promoted_chain_size[cidx];
        } );

        if ( policy_.max_cone_size > 0 && combined_size > policy_.max_cone_size )
          return;

        /* Promote only when both children are non-permanent AND/promoted-XOR nodes and both
         * are exclusively owned by this XOR (guaranteed to overwrite 1 and immediately free 1). */
        if ( all_children_non_perm_anchor && exclusive_non_perm_count == 2 &&
             ( !policy_.enable_xor_mbu_gatekeeper || in_xor_chain[idx] ) )
        {
          promoted_xor_set.insert( idx );
          promoted_chain_size[idx] = combined_size;
        }
      } );
    }

    /* Mark constants (if used) and primary inputs as initially live */
    auto mark_const_if_used = [&]( bool val ) {
      auto f = xag.get_constant( val );
      auto n = xag.get_node( f );
      if ( xag.fanout_size( n ) > 0 )
        live_nodes.insert( xag.node_to_index( n ) );
    };
    mark_const_if_used( false );
    mark_const_if_used( true );

    xag.foreach_pi( [&]( auto n ) {
      live_nodes.insert( xag.node_to_index( n ) );
    } );

    /* Compute linear fanin cones (fi) and complement parity in topological order */
    xag.foreach_node( [&]( auto n ) {
      uint32_t idx = xag.node_to_index( n );
      if ( is_anchor( idx, xag ) )
      {
        fi[idx] = {idx};
        fi_parity[idx] = false;

        if ( xag.is_xor( n ) && ( is_driver( idx ) || is_promoted_xor( idx ) ) )
        {
          std::vector<uint32_t> f_idx;
          bool par = false;
          xag.foreach_fanin( n, [&]( auto s ) {
            uint32_t u = xag.node_to_index( xag.get_node( s ) );
            f_idx.push_back( u );
            par ^= fi_parity[u] ^ xag.is_complemented( s );
          } );
          assert( f_idx.size() == 2 );
          anchor_xor_leaves[idx] = sym_diff( fi[f_idx[0]], fi[f_idx[1]] );
          anchor_xor_parity[idx] = par;
        }
      }
      else
      {
        assert( xag.is_xor( n ) );
        std::vector<uint32_t> f_idx;
        bool par = false;
        xag.foreach_fanin( n, [&]( auto s ) {
          uint32_t u = xag.node_to_index( xag.get_node( s ) );
          f_idx.push_back( u );
          par ^= fi_parity[u] ^ xag.is_complemented( s );
        } );
        assert( f_idx.size() == 2 );
        fi[idx] = sym_diff( fi[f_idx[0]], fi[f_idx[1]] );
        fi_parity[idx] = par;
      }
    } );

    /* Count future compute uses across all AND nodes, promoted XORs, and XOR output drivers */
    xag.foreach_gate( [&]( auto n ) {
      uint32_t idx = xag.node_to_index( n );
      if ( xag.is_and( n ) )
      {
        xag.foreach_fanin( n, [&]( auto s ) {
          uint32_t u = xag.node_to_index( xag.get_node( s ) );
          for ( auto l : fi[u] )
            compute_use_count[l]++;
          if ( !is_anchor( u, xag ) )
            pending_direct_xor_uses[u]++;
        } );
      }
      else if ( ( is_driver( idx ) || is_promoted_xor( idx ) ) && xag.is_xor( n ) )
      {
        for ( auto l : anchor_xor_leaves[idx] )
          compute_use_count[l]++;
      }
    } );

    /* Schedule gates in priority topological order */
    auto schedule = build_priority_schedule( xag );

    for ( auto idx : schedule )
    {
      auto n = xag.index_to_node( idx );

      if ( xag.is_and( n ) )
      {
        std::vector<uint32_t> f_idx;
        std::vector<bool> f_comp;
        xag.foreach_fanin( n, [&]( auto s ) {
          f_idx.push_back( xag.node_to_index( xag.get_node( s ) ) );
          f_comp.push_back( xag.is_complemented( s ) );
        } );
        assert( f_idx.size() == 2 );

        uint32_t u0 = f_idx[0], u1 = f_idx[1];
        bool c0 = f_comp[0], c1 = f_comp[1];

        /* Try to materialize non-anchor XOR fanins as persistent XOR nodes */
        if ( !is_live( u0 ) && !is_anchor( u0, xag ) )
        {
          std::set<uint32_t> forbidden;
          if ( is_live( u1 ) )
            forbidden.insert( u1 );
          else
            forbidden.insert( fi[u1].begin(), fi[u1].end() );
          try_materialize_persistent_xor( u0, forbidden, xag );
        }
        if ( !is_live( u1 ) && !is_anchor( u1, xag ) )
        {
          std::set<uint32_t> forbidden;
          if ( is_live( u0 ) )
            forbidden.insert( u0 );
          else
            forbidden.insert( fi[u0].begin(), fi[u0].end() );
          try_materialize_persistent_xor( u1, forbidden, xag );
        }

        bool u0_live = is_live( u0 );
        bool u1_live = is_live( u1 );

        /* Prepare any remaining non-live XOR fanins temporarily */
        std::vector<temp_xor_record> temp_recs;
        prepare_temp_xor_pair( !u0_live, u0, !u1_live, u1, temp_recs );

        /* Compute the AND node onto a clean ancilla qubit (reusing freed ancillae if available) */
        steps().push_back( {idx, compute_action{}} );

        /* Restore any temporary XOR fanins */
        undo_temp_xors( temp_recs );

        /* Record AND node as live and pin its uncomputation dependencies */
        and_repr repr;
        std::set<uint32_t> deps;

        if ( u0_live )
        {
          repr.left.nodes = {u0};
          repr.left.parity = c0;
          deps.insert( u0 );
        }
        else
        {
          repr.left.nodes = fi[u0];
          repr.left.parity = c0 ^ fi_parity[u0];
          deps.insert( fi[u0].begin(), fi[u0].end() );
        }

        if ( u1_live )
        {
          repr.right.nodes = {u1};
          repr.right.parity = c1;
          deps.insert( u1 );
        }
        else
        {
          repr.right.nodes = fi[u1];
          repr.right.parity = c1 ^ fi_parity[u1];
          deps.insert( fi[u1].begin(), fi[u1].end() );
        }

        live_nodes.insert( idx );
        live_and_nodes.insert( idx );
        and_fanin_repr[idx] = std::move( repr );
        if ( !is_driver( idx ) )
        {
          and_uncompute_deps[idx] = deps;
          for ( auto d : deps )
            pin_count[d]++;
        }

        /* Decrement compute use counts for both fanins of `n` */
        auto consume_fanin = [&]( uint32_t u ) {
          if ( live_xor_nodes.count( u ) > 0 && !is_promoted_xor( u ) )
          {
            xor_use_count[u]--;
            assert( xor_use_count[u] >= 0 );
          }
          else
          {
            for ( auto l : fi[u] )
            {
              compute_use_count[l]--;
              assert( compute_use_count[l] >= 0 );
            }
            if ( !is_anchor( u, xag ) )
            {
              pending_direct_xor_uses[u]--;
              assert( pending_direct_xor_uses[u] >= 0 );
            }
          }
        };
        consume_fanin( u0 );
        consume_fanin( u1 );

        /* Immediately uncompute any nodes that are no longer needed */
        cascade_uncompute( xag );
      }
      else if ( is_promoted_xor( idx ) && xag.is_xor( n ) )
      {
        auto const& leaves = anchor_xor_leaves[idx];
        bool par = anchor_xor_parity[idx];

        uint32_t chosen_target = pick_consumable_target( leaves, 1, {}, xag );
        for ( auto l : leaves )
        {
          compute_use_count[l]--;
          assert( compute_use_count[l] >= 0 );
        }

        if ( chosen_target != UINT32_MAX )
        {
          materialize_xor_onto_target( idx, chosen_target, leaves, par, xag );
        }
        else
        {
          steps().push_back( {idx, compute_action{leaves, std::nullopt, par}} );
          std::vector<poly_term> terms;
          for ( auto l : leaves )
          {
            poly_term pt;
            pt.is_quadratic = false;
            pt.linear_node = l;
            terms.push_back( pt );
          }
          live_nodes.insert( idx );
          live_xor_nodes.insert( idx );
          xor_poly_terms[idx] = std::move( terms );
          set_xor_deps( idx, collect_deps_from_terms( xor_poly_terms[idx] ) );
          cascade_uncompute( xag );
        }
      }
      else if ( is_driver( idx ) && xag.is_xor( n ) )
      {
        auto const& leaves = anchor_xor_leaves[idx];
        bool par = anchor_xor_parity[idx];

        uint32_t chosen_target = pick_consumable_target( leaves, 1, {}, xag, false );

        if ( chosen_target != UINT32_MAX )
        {
          bool target_was_xor = ( live_xor_nodes.count( chosen_target ) > 0 );
          steps().push_back( {idx, compute_inplace_action{chosen_target, leaves, par}} );
          live_nodes.erase( chosen_target );
          if ( target_was_xor )
          {
            live_xor_nodes.erase( chosen_target );
            clear_xor_deps( chosen_target );
            xor_poly_terms.erase( chosen_target );
          }
          else
          {
            live_and_nodes.erase( chosen_target );
            clear_and_deps( chosen_target );
            and_fanin_repr.erase( chosen_target );
          }
        }
        else
        {
          steps().push_back( {idx, compute_action{leaves, std::nullopt, par}} );
        }

        live_nodes.insert( idx );

        for ( auto l : leaves )
        {
          compute_use_count[l]--;
          assert( compute_use_count[l] >= 0 );
        }

        cascade_uncompute( xag );
      }
    }

    /* Final cleanup pass: guarantee every non-output ancilla is uncomputed */
    cascade_uncompute( xag );

    /* Verify invariant: no non-permanent AND or XOR nodes remain live */
    for ( auto a_idx : live_and_nodes )
    {
      assert( is_permanent( a_idx, xag ) );
      (void)a_idx;
    }
    assert( live_xor_nodes.empty() );

    return true;
  }
};

} // namespace caterpillar
