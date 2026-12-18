#include <catch.hpp>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include <caterpillar/details/utils.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/xag_mapping_strategy.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/networks/netlist.hpp>

#include "../test_xag.hpp"

using namespace caterpillar;
using namespace mockturtle;
using namespace tweedledum;

namespace
{

struct synth_result
{
  bool ok{false};
  std::string err;
  uint32_t prop_qubits{0};
  uint32_t prop_tcount{0};
  uint32_t prop_tdepth{0};
  uint32_t base_qubits{0};
  uint32_t base_tcount{0};
  uint32_t base_tdepth{0};
  size_t num_measure_uncomputes{0};
};

synth_result run_and_verify( xag_network const& xag, bool verbose = false )
{
  synth_result res;

  /* Baseline: XAG mapping strategy */
  xag_mapping_strategy base_strategy;
  netlist<stg_gate> base_qnet;
  logic_network_synthesis( base_qnet, xag, base_strategy );
  auto [base_cnot, base_tc, base_td] = caterpillar::detail::qc_stats( base_qnet, false );
  (void)base_cnot;
  res.base_qubits = base_qnet.num_qubits();
  res.base_tcount = base_tc;
  res.base_tdepth = base_td;

  /* Proposed strategy */
  proposal2_mapping_strategy prop_strategy;
  netlist<stg_gate> prop_qnet;
  measurement_circuit mcirc;
  logic_network_synthesis_params ps;
  ps.verbose = verbose;
  ps.mcirc = &mcirc;
  logic_network_synthesis_stats st;

  bool synth_ok = logic_network_synthesis( prop_qnet, xag, prop_strategy, {}, ps, &st );
  if ( !synth_ok )
  {
    res.err = "logic_network_synthesis returned false";
    return res;
  }

  auto [prop_cnot, prop_tc, prop_td] = caterpillar::detail::qc_stats( prop_qnet, false );
  (void)prop_cnot;
  res.prop_qubits = prop_qnet.num_qubits();
  res.prop_tcount = prop_tc;
  res.prop_tdepth = prop_td;

  for ( auto const& g : mcirc.gates )
  {
    if ( g.kind == measurement_gate::kind_t::measure_uncompute )
      res.num_measure_uncomputes++;
  }

  if ( verbose )
  {
    print_mapping_strategy( prop_strategy );
    std::ostringstream oss;
    write_qasm_with_measurements( mcirc, oss );
    std::cout << oss.str() << std::endl;
  }

  res.ok = verify_measurement_circuit( mcirc, xag, &res.err );
  return res;
}

xag_network make_random_xag( uint32_t seed, uint32_t n_pis, uint32_t n_gates, uint32_t n_pos )
{
  std::mt19937 rng( seed );
  xag_network xag;
  std::vector<xag_network::signal> pool;
  for ( uint32_t i = 0; i < n_pis; ++i )
  {
    pool.push_back( xag.create_pi() );
  }

  for ( uint32_t g = 0; g < n_gates; ++g )
  {
    uint32_t i1 = rng() % pool.size();
    uint32_t i2 = rng() % pool.size();
    if ( i1 == i2 )
      i2 = ( i1 + 1 ) % pool.size();

    auto s1 = ( rng() % 3 == 0 ) ? !pool[i1] : pool[i1];
    auto s2 = ( rng() % 3 == 0 ) ? !pool[i2] : pool[i2];

    xag_network::signal out;
    if ( rng() % 2 == 0 )
      out = xag.create_and( s1, s2 );
    else
      out = xag.create_xor( s1, s2 );
    pool.push_back( out );
  }

  for ( uint32_t o = 0; o < n_pos; ++o )
  {
    uint32_t idx = pool.size() - 1 - ( o % std::min<uint32_t>( n_gates, static_cast<uint32_t>( pool.size() ) ) );
    auto s = ( rng() % 4 == 0 ) ? !pool[idx] : pool[idx];
    xag.create_po( s );
  }

  return xag;
}

} // namespace

TEST_CASE( "proposal2: thesis Fig 4.1-4.10 core example (x0*x1 ^ x2*x3) & x4", "[proposal2]" )
{
  xag_network xag;
  auto x0 = xag.create_pi();
  auto x1 = xag.create_pi();
  auto x2 = xag.create_pi();
  auto x3 = xag.create_pi();
  auto x4 = xag.create_pi();

  auto a1 = xag.create_and( x0, x1 );
  auto a2 = xag.create_and( x2, x3 );
  auto xr = xag.create_xor( a1, a2 );
  auto out = xag.create_and( xr, x4 );
  xag.create_po( out );

  auto res = run_and_verify( xag );
  INFO( res.err );
  CHECK( res.ok );
  CHECK( res.prop_tcount == res.base_tcount );
  CHECK( res.prop_qubits < res.base_qubits );
  CHECK( res.num_measure_uncomputes >= 1 );
}

TEST_CASE( "proposal2: thesis Fig 4.5 extended XOR (x0*x1 ^ x2*x3 ^ x4*x5) & x6", "[proposal2]" )
{
  xag_network xag;
  auto x0 = xag.create_pi();
  auto x1 = xag.create_pi();
  auto x2 = xag.create_pi();
  auto x3 = xag.create_pi();
  auto x4 = xag.create_pi();
  auto x5 = xag.create_pi();
  auto x6 = xag.create_pi();

  auto a1 = xag.create_and( x0, x1 );
  auto a2 = xag.create_and( x2, x3 );
  auto a3 = xag.create_and( x4, x5 );
  auto xr1 = xag.create_xor( a1, a2 );
  auto xr2 = xag.create_xor( xr1, a3 );
  auto out = xag.create_and( xr2, x6 );
  xag.create_po( out );

  auto res = run_and_verify( xag );
  INFO( res.err );
  CHECK( res.ok );
  CHECK( res.prop_tcount == res.base_tcount );
  CHECK( res.prop_qubits <= res.base_qubits - 2 );
  CHECK( res.num_measure_uncomputes >= 1 );
}

TEST_CASE( "proposal2: complemented edges inside AND and XOR", "[proposal2]" )
{
  xag_network xag;
  auto x0 = xag.create_pi();
  auto x1 = xag.create_pi();
  auto x2 = xag.create_pi();
  auto x3 = xag.create_pi();
  auto x4 = xag.create_pi();

  auto a1 = xag.create_and( !x0, x1 );
  auto a2 = xag.create_and( x2, !x3 );
  auto a3 = xag.create_and( !x0, !x2 );
  auto xr = xag.create_xor( !a1, a2 );
  auto xr2 = xag.create_xor( xr, !a3 );
  auto out = xag.create_and( !xr2, !x4 );
  xag.create_po( !out );

  auto res = run_and_verify( xag );
  INFO( res.err );
  CHECK( res.ok );
  CHECK( res.prop_tcount == res.base_tcount );
  CHECK( res.prop_qubits <= res.base_qubits );
}

TEST_CASE( "proposal2: all 21 standard test_xag benchmarks", "[proposal2]" )
{
  for ( uint32_t i = 1; i <= 21; ++i )
  {
    DYNAMIC_SECTION( "test_xag #" << i )
    {
      auto xag = caterpillar::test::get_xag( i );
      auto res = run_and_verify( xag );
      INFO( "xag #" << i << " error: " << res.err );
      CHECK( res.ok );
      CHECK( res.prop_tcount == res.base_tcount );
      CHECK( res.prop_qubits <= res.base_qubits );
    }
  }
}

TEST_CASE( "proposal2: 60 randomized XAG networks with complements and multiple outputs", "[proposal2]" )
{
  uint32_t total_base_qubits = 0;
  uint32_t total_prop_qubits = 0;
  uint32_t reduced_count = 0;

  for ( uint32_t seed = 1; seed <= 60; ++seed )
  {
    uint32_t n_pis = 4 + ( seed % 3 );    /* 4..6 PIs */
    uint32_t n_gates = 6 + ( seed % 10 ); /* 6..15 gates */
    uint32_t n_pos = 1 + ( seed % 3 );    /* 1..3 POs */
    auto xag = make_random_xag( seed * 97 + 13, n_pis, n_gates, n_pos );

    /* Skip if total qubits would exceed state-vector simulation budget */
    proposal2_mapping_strategy probe_strat;
    netlist<stg_gate> probe_net;
    logic_network_synthesis( probe_net, xag, probe_strat );
    if ( probe_net.num_qubits() > 20 )
      continue;

    auto res = run_and_verify( xag );
    INFO( "seed=" << seed << " error=" << res.err );
    REQUIRE( res.ok );
    CHECK( res.prop_tcount == res.base_tcount );
    CHECK( res.prop_qubits <= res.base_qubits );

    total_base_qubits += res.base_qubits;
    total_prop_qubits += res.prop_qubits;
    if ( res.prop_qubits < res.base_qubits )
      reduced_count++;
  }

  std::cout << "[proposal2 random 60] total_base_qubits=" << total_base_qubits
            << " total_prop_qubits=" << total_prop_qubits
            << " reduced_circuits=" << reduced_count << std::endl;
}

TEST_CASE( "proposal2: large-scale stress test (200-400 gates, no state-vector sim)", "[proposal2]" )
{
  for ( uint32_t seed = 100; seed < 110; ++seed )
  {
    auto xag = make_random_xag( seed * 131 + 7, 16, 250 + ( seed % 5 ) * 40, 8 );

    xag_mapping_strategy base_strategy;
    netlist<stg_gate> base_qnet;
    logic_network_synthesis( base_qnet, xag, base_strategy );
    auto [base_cnot, base_tc, base_td] = caterpillar::detail::qc_stats( base_qnet, false );
    (void)base_cnot;
    (void)base_td;

    proposal2_mapping_strategy prop_strategy;
    netlist<stg_gate> prop_qnet;
    measurement_circuit mcirc;
    logic_network_synthesis_params ps;
    ps.mcirc = &mcirc;
    REQUIRE( logic_network_synthesis( prop_qnet, xag, prop_strategy, {}, ps ) );
    auto [prop_cnot, prop_tc, prop_td] = caterpillar::detail::qc_stats( prop_qnet, false );
    (void)prop_cnot;
    (void)prop_td;

    CHECK( prop_tc == base_tc );
    CHECK( prop_qnet.num_qubits() <= base_qnet.num_qubits() );
  }
}
