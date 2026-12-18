// Hypothesis test for the 2021 T-count discrepancy: count T on proposal2 netlists with
// (a) the current qc_stats and (b) a variant WITHOUT the "hadamard resets the mask" rule
// (i.e. a counter that does not know about measurement-based reset of reused ancillas).
#include <caterpillar/details/utils.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>
#include <lorina/verilog.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/networks/netlist.hpp>
#include <iostream>
int main( int argc, char** argv )
{
  for ( int i = 1; i < argc; ++i )
  {
    mockturtle::xag_network xag;
    if ( lorina::read_verilog( argv[i], mockturtle::verilog_reader( xag ) ) != lorina::return_code::success ) continue;
    uint32_t ands = 0;
    xag.foreach_gate( [&]( auto n ) { if ( xag.is_and( n ) ) ++ands; } );
    caterpillar::proposal2_policy pol;
    caterpillar::proposal2_mapping_strategy st( pol );
    tweedledum::netlist<caterpillar::stg_gate> circ;
    caterpillar::measurement_circuit mc;
    caterpillar::logic_network_synthesis_params ps; ps.mcirc = &mc;
    caterpillar::logic_network_synthesis( circ, xag, st, {}, ps );
    auto [cn, tnew, td] = caterpillar::detail::qc_stats( circ, false );
    std::vector<bool> mask( circ.num_qubits(), false );
    uint32_t told = 0, nh = 0;
    circ.foreach_cgate( [&]( auto const& n ) {
      auto const& g = n.gate;
      if ( g.is( tweedledum::gate_set::hadamard ) ) { ++nh; return; }
      if ( g.num_controls() == 2 ) { auto t = g.targets()[0]; if ( !mask[t] ) told += 4; mask[t] = !mask[t]; }
    } );
    std::cout << argv[i] << " ands=" << ands << " 4*ands=" << 4 * ands << " T_current=" << tnew
              << " T_without_H_reset=" << told << " hadamards=" << nh << " qubits=" << circ.num_qubits() << "\n";
  }
}
