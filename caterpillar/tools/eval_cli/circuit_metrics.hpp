#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include <caterpillar/details/utils.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/topo_view.hpp>
#include <tweedledum/gates/gate_set.hpp>
#include <tweedledum/networks/netlist.hpp>

namespace caterpillar::eval
{

struct xag_metrics
{
  uint32_t num_pis{0};
  uint32_t num_pos{0};
  uint32_t num_ands{0};
  uint32_t num_xors{0};
  uint32_t and_depth{0};
};

struct circuit_metrics
{
  uint32_t qubits{0};
  uint32_t ancillas{0};
  uint32_t toffoli_compute{0};
  uint32_t toffoli_uncompute{0};
  uint32_t t_count{0};             /* 4T compute + 0T MBU uncompute */
  uint32_t t_count_unitary_4t{0};  /* 4T compute + 4T unitary uncompute */
  uint32_t t_count_unitary_7t{0};  /* 7T compute + 7T unitary uncompute */
  uint32_t t_depth{0};
  uint32_t cnot_count{0};
  uint32_t measurements{0};        /* Extended XOR-MBU measurement count */
  uint32_t m_count{0};             /* Total MBU uncompute measurements (single-AND + extended) */
  uint32_t m_depth{0};             /* Critical-path depth of measurement-feedback layers */
  uint32_t cz_corrections{0};      /* Total classically controlled CZ corrections */
  uint32_t max_cz_per_mbu{0};      /* Peak CZ pairs triggered by a single MBU measurement */
  uint32_t ccz_corrections{0};     /* Total classically controlled CCZ corrections (deg-3 MBU) */
  double t_count_exp_4t_ccz{0.0};  /* Expected T-count with 4T clean-ancilla CCZ (+2.0T/CCZ) */
  double t_count_exp_7t_ccz{0.0};  /* Expected T-count with 7T ancilla-free CCZ (+3.5T/CCZ) */
  uint32_t t_count_worst_7t_ccz{0};/* Worst-case T-count with 7T ancilla-free CCZ (+7T/CCZ) */
  uint32_t ftqc_depth_r1{0};       /* Combined T-depth + M-depth DAG critical path (reaction ratio r=1) */
  double exec_time_us_tau1{0.0};   /* Exact DAG exec time (us), t_T=10us, tau_r=1us */
  double exec_time_us_tau10{0.0};  /* Exact DAG exec time (us), t_T=10us, tau_r=10us */
  double exec_time_us_tau50{0.0};  /* Exact DAG exec time (us), t_T=10us, tau_r=50us */
  double exec_time_us_tau10_cz{0.0}; /* DAG exec time (us), t_T=10us, tau_r=10us, serialized CZ=10us */
  uint64_t spacetime_volume{0};    /* qubits * t_depth */
  uint64_t ftqc_volume_r1{0};      /* qubits * ftqc_depth_r1 */
  double vol_us_tau1{0.0};         /* qubits * exec_time_us_tau1 */
  double vol_us_tau10{0.0};        /* qubits * exec_time_us_tau10 */
  double vol_us_tau50{0.0};        /* qubits * exec_time_us_tau50 */
  double vol_us_tau10_cz{0.0};     /* qubits * exec_time_us_tau10_cz */
  double active_volume_distill{0.0};      /* Litinski-Nickerson AV (w_T=35, w_CNOT=2, E[w_CZ]=1, w_M=1) */
  double active_volume_cultiv{0.0};       /* Cultivation-era AV (w_T=15, w_CNOT=2, E[w_CZ]=1, w_M=1) */
  double active_volume_cultiv_worst{0.0}; /* Worst-case CZ AV (w_T=15, w_CNOT=2, w_CZ=2, w_M=1) */
  double runtime_ms{0.0};
};

inline xag_metrics compute_xag_metrics( mockturtle::xag_network const& xag )
{
  xag_metrics m;
  m.num_pis = xag.num_pis();
  m.num_pos = xag.num_pos();

  mockturtle::topo_view topo{xag};
  std::vector<uint32_t> level( xag.size(), 0u );

  topo.foreach_gate( [&]( auto const& n ) {
    uint32_t max_fanin = 0u;
    xag.foreach_fanin( n, [&]( auto const& f ) {
      auto cn = xag.get_node( f );
      max_fanin = std::max( max_fanin, level[xag.node_to_index( cn )] );
    } );
    if ( xag.is_and( n ) )
    {
      m.num_ands++;
      level[xag.node_to_index( n )] = max_fanin + 1u;
    }
    else if ( xag.is_xor( n ) )
    {
      m.num_xors++;
      level[xag.node_to_index( n )] = max_fanin;
    }
  } );

  uint32_t max_depth = 0u;
  xag.foreach_po( [&]( auto const& f ) {
    max_depth = std::max( max_depth, level[xag.node_to_index( xag.get_node( f ) )] );
  } );
  m.and_depth = max_depth;
  return m;
}

inline circuit_metrics compute_circuit_metrics( tweedledum::netlist<caterpillar::stg_gate> const& circ,
                                                uint32_t num_pis,
                                                uint32_t num_pos,
                                                caterpillar::measurement_circuit const* mcirc,
                                                double runtime_ms )
{
  circuit_metrics cm;
  cm.qubits = circ.num_qubits();
  cm.ancillas = ( cm.qubits > num_pis + num_pos ) ? ( cm.qubits - num_pis - num_pos ) : 0u;

  auto [cnot, tcount, tdepth] = caterpillar::detail::qc_stats( circ, false );
  cm.cnot_count = cnot;
  cm.t_count = tcount;
  cm.t_depth = tdepth;
  cm.spacetime_volume = static_cast<uint64_t>( cm.qubits ) * static_cast<uint64_t>( cm.t_depth );
  cm.runtime_ms = runtime_ms;

  /* Track compute vs uncompute Toffolis to model unitary vs post-MBU (MBUndo) T-counts */
  std::vector<bool> mask( circ.num_qubits(), false );
  circ.foreach_cgate( [&]( auto const& gate ) {
    auto t = gate.gate.targets()[0];
    if ( gate.gate.is( tweedledum::gate_set::hadamard ) )
    {
      mask[t] = false;
    }
    else if ( gate.gate.num_controls() == 2 )
    {
      if ( !mask[t] )
        cm.toffoli_compute++;
      else
        cm.toffoli_uncompute++;
      mask[t] = !mask[t];
    }
  } );

  cm.t_count_unitary_4t = 4u * ( cm.toffoli_compute + cm.toffoli_uncompute );
  cm.t_count_unitary_7t = 7u * ( cm.toffoli_compute + cm.toffoli_uncompute );

  /* Compute M-count, M-depth, CZ corrections, and combined FTQC reaction depth (r=1) */
  auto sync_and_inc = []( std::vector<uint32_t>& arr, std::vector<uint32_t> const& qs, uint32_t inc ) {
    uint32_t d = 0u;
    for ( auto q : qs )
    {
      if ( q < arr.size() )
        d = std::max( d, arr[q] );
    }
    d += inc;
    for ( auto q : qs )
    {
      if ( q < arr.size() )
        arr[q] = d;
    }
  };

  auto compute_dag_time_us = [&]( double t_step_us, double tau_r_us, double cz_step_us = 0.0 ) -> double {
    const uint32_t nq = ( mcirc != nullptr ) ? std::max( cm.qubits, mcirc->num_qubits ) : cm.qubits;
    std::vector<double> tm( nq, 0.0 );
    std::vector<bool> tmask( nq, false );

    auto sync_inc_d = [&]( std::vector<uint32_t> const& qs, double inc ) {
      double d = 0.0;
      for ( auto q : qs )
        if ( q < tm.size() )
          d = std::max( d, tm[q] );
      d += inc;
      for ( auto q : qs )
        if ( q < tm.size() )
          tm[q] = d;
    };

    if ( mcirc != nullptr )
    {
      for ( auto const& g : mcirc->gates )
      {
        if ( g.kind == caterpillar::measurement_gate::kind_t::cx )
        {
          uint32_t c = g.controls[0].first, tgt = g.target;
          tm[tgt] = std::max( tm[c], tm[tgt] );
        }
        else if ( g.kind == caterpillar::measurement_gate::kind_t::mcx )
        {
          uint32_t tgt = g.target;
          if ( g.controls.size() == 1 )
          {
            uint32_t c = g.controls[0].first;
            tm[tgt] = std::max( tm[c], tm[tgt] );
          }
          else if ( g.controls.size() == 2 )
          {
            uint32_t c1 = g.controls[0].first, c2 = g.controls[1].first;
            if ( !tmask[tgt] )
            {
              tm[tgt] = std::max( std::max( tm[tgt] + 2.0 * t_step_us, tm[c1] + t_step_us ), tm[c2] + t_step_us );
              tm[c1] += t_step_us;
              tm[c2] += t_step_us;
            }
            else
            {
              sync_inc_d( {tgt, c1, c2}, tau_r_us );
            if ( cz_step_us > 0.0 ) sync_inc_d( {c1, c2}, cz_step_us );
              if ( cz_step_us > 0.0 ) sync_inc_d( {c1, c2}, cz_step_us );
            }
            tmask[tgt] = !tmask[tgt];
          }
        }
        else if ( g.kind == caterpillar::measurement_gate::kind_t::measure_uncompute )
        {
          tmask[g.target] = false;
          std::vector<uint32_t> inv;
          inv.reserve( 1u + g.z_qubits.size() + 2u * g.cz_qubits.size() + 3u * g.ccz_qubits.size() );
          inv.push_back( g.target );
          for ( auto zq : g.z_qubits ) inv.push_back( zq );
          for ( auto const& [u, v] : g.cz_qubits ) { inv.push_back( u ); inv.push_back( v ); }
          for ( auto const& tri : g.ccz_qubits ) { inv.push_back( tri[0] ); inv.push_back( tri[1] ); inv.push_back( tri[2] ); }
          double inc = tau_r_us + 2.0 * t_step_us * static_cast<double>( g.ccz_qubits.size() );
          sync_inc_d( inv, inc );
          if ( cz_step_us > 0.0 )
          {
            for ( auto const& [u, v] : g.cz_qubits )
              sync_inc_d( {u, v}, cz_step_us );
          }
        }
      }
    }
    else
    {
      circ.foreach_cgate( [&]( auto const& gate ) {
        auto tgt = gate.gate.targets()[0];
        if ( gate.gate.is( tweedledum::gate_set::hadamard ) )
        {
          tmask[tgt] = false;
          tm[tgt] += tau_r_us;
        }
        else if ( gate.gate.is( tweedledum::gate_set::cz ) )
        {
          auto c = gate.gate.controls()[0];
          sync_inc_d( {c, tgt}, 0.0 );
        }
        else if ( gate.gate.is( tweedledum::gate_set::cx ) || gate.gate.num_controls() == 1 )
        {
          auto c = gate.gate.controls()[0];
          tm[tgt] = std::max( tm[c], tm[tgt] );
        }
        else if ( gate.gate.num_controls() == 2 )
        {
          auto c1 = gate.gate.controls()[0], c2 = gate.gate.controls()[1];
          if ( !tmask[tgt] )
          {
            tm[tgt] = std::max( std::max( tm[tgt] + 2.0 * t_step_us, tm[c1] + t_step_us ), tm[c2] + t_step_us );
            tm[c1] += t_step_us;
            tm[c2] += t_step_us;
          }
          else
          {
            sync_inc_d( {tgt, c1, c2}, tau_r_us );
          }
          tmask[tgt] = !tmask[tgt];
        }
      } );
    }
    return tm.empty() ? 0.0 : *std::max_element( tm.begin(), tm.end() );
  };

  cm.exec_time_us_tau1  = compute_dag_time_us( 10.0, 1.0 );
  cm.exec_time_us_tau10 = compute_dag_time_us( 10.0, 10.0 );
  cm.exec_time_us_tau50 = compute_dag_time_us( 10.0, 50.0, 0.0 );
  cm.exec_time_us_tau10_cz = compute_dag_time_us( 10.0, 10.0, 10.0 );
  cm.vol_us_tau1  = static_cast<double>( cm.qubits ) * cm.exec_time_us_tau1;
  cm.vol_us_tau10 = static_cast<double>( cm.qubits ) * cm.exec_time_us_tau10;
  cm.vol_us_tau50 = static_cast<double>( cm.qubits ) * cm.exec_time_us_tau50;
  cm.vol_us_tau10_cz = static_cast<double>( cm.qubits ) * cm.exec_time_us_tau10_cz;

  if ( mcirc != nullptr )
  {
    const uint32_t nq = std::max( cm.qubits, mcirc->num_qubits );
    std::vector<uint32_t> md( nq, 0u );
    std::vector<uint32_t> ft( nq, 0u );
    std::vector<bool> mmask( nq, false );

    for ( auto const& g : mcirc->gates )
    {
      switch ( g.kind )
      {
      case caterpillar::measurement_gate::kind_t::pauli_x:
        break;
      case caterpillar::measurement_gate::kind_t::cx:
      {
        uint32_t c = g.controls[0].first;
        uint32_t t = g.target;
        uint32_t d_m = std::max( md[c], md[t] );
        md[t] = d_m;
        uint32_t d_f = std::max( ft[c], ft[t] );
        ft[t] = d_f;
        break;
      }
      case caterpillar::measurement_gate::kind_t::mcx:
      {
        uint32_t t = g.target;
        if ( g.controls.size() == 1 )
        {
          uint32_t c = g.controls[0].first;
          md[t] = std::max( md[c], md[t] );
          ft[t] = std::max( ft[c], ft[t] );
        }
        else if ( g.controls.size() == 2 )
        {
          uint32_t c1 = g.controls[0].first;
          uint32_t c2 = g.controls[1].first;
          if ( !mmask[t] )
          {
            /* 4T compute Toffoli: propagate m_depth without increment; T-depth +2/+1 */
            uint32_t dm = std::max( md[t], std::max( md[c1], md[c2] ) );
            md[t] = dm;
            md[c1] = dm;
            md[c2] = dm;

            ft[t] = std::max( std::max( ft[t] + 2u, ft[c1] + 1u ), ft[c2] + 1u );
            ft[c1] = ft[c1] + 1u;
            ft[c2] = ft[c2] + 1u;
          }
          else
          {
            /* Single-AND 0T MBU uncompute: measure t -> classical CZ(c1, c2) */
            cm.m_count++;
            cm.cz_corrections++;
            cm.max_cz_per_mbu = std::max( cm.max_cz_per_mbu, 1u );
            std::vector<uint32_t> involved{t, c1, c2};
            sync_and_inc( md, involved, 1u );
            sync_and_inc( ft, involved, 1u );
          }
          mmask[t] = !mmask[t];
        }
        break;
      }
      case caterpillar::measurement_gate::kind_t::measure_uncompute:
      {
        cm.measurements++;
        cm.m_count++;
        cm.cz_corrections += static_cast<uint32_t>( g.cz_qubits.size() );
        cm.max_cz_per_mbu = std::max( cm.max_cz_per_mbu, static_cast<uint32_t>( g.cz_qubits.size() ) );
        cm.ccz_corrections += static_cast<uint32_t>( g.ccz_qubits.size() );
        mmask[g.target] = false;

        std::vector<uint32_t> involved;
        involved.reserve( 1u + g.z_qubits.size() + 2u * g.cz_qubits.size() + 3u * g.ccz_qubits.size() );
        involved.push_back( g.target );
        for ( auto zq : g.z_qubits )
          involved.push_back( zq );
        for ( auto const& [u, v] : g.cz_qubits )
        {
          involved.push_back( u );
          involved.push_back( v );
        }
        for ( auto const& tri : g.ccz_qubits )
        {
          involved.push_back( tri[0] );
          involved.push_back( tri[1] );
          involved.push_back( tri[2] );
        }
        sync_and_inc( md, involved, 1u );
        /* Conservative FTQC depth: +1 reaction + 2 T-depth per CCZ in worst case */
        uint32_t ft_inc = 1u + 2u * static_cast<uint32_t>( g.ccz_qubits.size() );
        sync_and_inc( ft, involved, ft_inc );
        break;
      }
      }
    }

    cm.m_depth = md.empty() ? 0u : *std::max_element( md.begin(), md.end() );
    cm.ftqc_depth_r1 = ft.empty() ? 0u : *std::max_element( ft.begin(), ft.end() );
  }
  else
  {
    const uint32_t nq = cm.qubits;
    std::vector<uint32_t> md( nq, 0u );
    std::vector<uint32_t> ft( nq, 0u );
    std::vector<bool> mmask( nq, false );

    circ.foreach_cgate( [&]( auto const& gate ) {
      auto t = gate.gate.targets()[0];
      if ( gate.gate.is( tweedledum::gate_set::hadamard ) )
      {
        cm.measurements++;
        cm.m_count++;
        mmask[t] = false;
        md[t] += 1u;
        ft[t] += 1u;
      }
      else if ( gate.gate.is( tweedledum::gate_set::cz ) )
      {
        auto c = gate.gate.controls()[0];
        cm.cz_corrections++;
        std::vector<uint32_t> involved{c, t};
        sync_and_inc( md, involved, 0u );
        sync_and_inc( ft, involved, 0u );
      }
      else if ( gate.gate.is( tweedledum::gate_set::cx ) || gate.gate.num_controls() == 1 )
      {
        auto c = gate.gate.controls()[0];
        md[t] = std::max( md[c], md[t] );
        ft[t] = std::max( ft[c], ft[t] );
      }
      else if ( gate.gate.num_controls() == 2 )
      {
        auto c1 = gate.gate.controls()[0];
        auto c2 = gate.gate.controls()[1];
        if ( !mmask[t] )
        {
          uint32_t dm = std::max( md[t], std::max( md[c1], md[c2] ) );
          md[t] = dm;
          md[c1] = dm;
          md[c2] = dm;

          ft[t] = std::max( std::max( ft[t] + 2u, ft[c1] + 1u ), ft[c2] + 1u );
          ft[c1] = ft[c1] + 1u;
          ft[c2] = ft[c2] + 1u;
        }
        else
        {
          cm.m_count++;
          cm.cz_corrections++;
          cm.max_cz_per_mbu = std::max( cm.max_cz_per_mbu, 1u );
          std::vector<uint32_t> involved{t, c1, c2};
          sync_and_inc( md, involved, 1u );
          sync_and_inc( ft, involved, 1u );
        }
        mmask[t] = !mmask[t];
      }
    } );

    cm.m_depth = md.empty() ? 0u : *std::max_element( md.begin(), md.end() );
    cm.ftqc_depth_r1 = ft.empty() ? 0u : *std::max_element( ft.begin(), ft.end() );
  }

  cm.t_count = 4u * cm.toffoli_compute;
  if ( mcirc != nullptr )
  {
    const uint32_t nq = std::max( cm.qubits, mcirc->num_qubits );
    std::vector<uint32_t> td( nq, 0u );
    std::vector<bool> tmask( nq, false );
    uint32_t exact_cnot = 0u;
    for ( auto const& g : mcirc->gates )
    {
      if ( g.kind == caterpillar::measurement_gate::kind_t::cx )
      {
        exact_cnot++;
        uint32_t c = g.controls[0].first, t = g.target;
        td[t] = std::max( td[c], td[t] );
      }
      else if ( g.kind == caterpillar::measurement_gate::kind_t::mcx )
      {
        uint32_t t = g.target;
        if ( g.controls.size() == 1 )
        {
          exact_cnot++;
          uint32_t c = g.controls[0].first;
          td[t] = std::max( td[c], td[t] );
        }
        else if ( g.controls.size() == 2 )
        {
          uint32_t c1 = g.controls[0].first, c2 = g.controls[1].first;
          if ( !tmask[t] )
          {
            td[t] = std::max( std::max( td[t] + 2u, td[c1] + 1u ), td[c2] + 1u );
            td[c1] += 1u;
            td[c2] += 1u;
          }
          else
          {
            uint32_t d = std::max( td[t], std::max( td[c1], td[c2] ) );
            td[t] = td[c1] = td[c2] = d;
          }
          tmask[t] = !tmask[t];
        }
      }
      else if ( g.kind == caterpillar::measurement_gate::kind_t::measure_uncompute )
      {
        tmask[g.target] = false;
        std::vector<uint32_t> inv{g.target};
        for ( auto zq : g.z_qubits ) inv.push_back( zq );
        for ( auto const& [u, v] : g.cz_qubits ) { inv.push_back( u ); inv.push_back( v ); }
        for ( auto const& tri : g.ccz_qubits ) { inv.push_back( tri[0] ); inv.push_back( tri[1] ); inv.push_back( tri[2] ); }
        sync_and_inc( td, inv, 0u );
      }
    }
    cm.cnot_count = exact_cnot;
    cm.t_depth = td.empty() ? 0u : *std::max_element( td.begin(), td.end() );
    cm.spacetime_volume = static_cast<uint64_t>( cm.qubits ) * static_cast<uint64_t>( cm.t_depth );
  }

  cm.t_count_exp_4t_ccz = static_cast<double>( cm.t_count ) + 2.0 * static_cast<double>( cm.ccz_corrections );
  cm.t_count_exp_7t_ccz = static_cast<double>( cm.t_count ) + 3.5 * static_cast<double>( cm.ccz_corrections );
  cm.t_count_worst_7t_ccz = cm.t_count + 7u * cm.ccz_corrections;
  cm.ftqc_volume_r1 = static_cast<uint64_t>( cm.qubits ) * static_cast<uint64_t>( cm.ftqc_depth_r1 );
  cm.active_volume_distill = 35.0 * static_cast<double>( cm.toffoli_compute )
                           + 2.0 * static_cast<double>( cm.cnot_count )
                           + 1.0 * static_cast<double>( cm.cz_corrections )
                           + 1.0 * static_cast<double>( cm.m_count )
                           + 17.5 * static_cast<double>( cm.ccz_corrections );
  cm.active_volume_cultiv  = 20.0 * static_cast<double>( cm.toffoli_compute )
                           + 2.0 * static_cast<double>( cm.cnot_count )
                           + 1.0 * static_cast<double>( cm.cz_corrections )
                           + 1.0 * static_cast<double>( cm.m_count )
                           + 10.0 * static_cast<double>( cm.ccz_corrections );
  cm.active_volume_cultiv_worst = 20.0 * static_cast<double>( cm.toffoli_compute )
                                + 2.0 * static_cast<double>( cm.cnot_count )
                                + 2.0 * static_cast<double>( cm.cz_corrections )
                                + 1.0 * static_cast<double>( cm.m_count )
                                + 20.0 * static_cast<double>( cm.ccz_corrections );

  return cm;
}

} // namespace caterpillar::eval
