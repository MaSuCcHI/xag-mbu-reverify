// Export baseline (xag_mapping), gemini_eager and hybrid circuits plus their reported metrics,
// so that an independent script can recount and simulate them.
// Usage: export_circuits <in.v> <out_prefix>
//   writes <out_prefix>.{baseline.net,eager.qasm,hybrid.qasm,metrics.json}
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/xag_mapping_strategy.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>
#include <lorina/verilog.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/networks/netlist.hpp>
#include <json.hpp>
#include <fstream>
#include <iostream>
#include "tools/eval_cli/circuit_metrics.hpp"

using json = nlohmann::json;

static json mj( caterpillar::eval::circuit_metrics const& m )
{
  return {{"qubits", m.qubits}, {"t_count", m.t_count}, {"t_depth", m.t_depth}, {"cnot_count", m.cnot_count},
          {"m_count", m.m_count}, {"cz_corrections", m.cz_corrections}, {"ccz_corrections", m.ccz_corrections},
          {"toffoli_compute", m.toffoli_compute}, {"toffoli_uncompute", m.toffoli_uncompute}};
}

static void io_header( std::ostream& os, caterpillar::measurement_circuit const& mc )
{
  os << "// inputs";
  for ( auto q : mc.input_qubits ) os << " " << q;
  os << "\n// outputs";
  for ( auto q : mc.output_qubits ) os << " " << q;
  os << "\n";
}

int main( int argc, char** argv )
{
  if ( argc < 3 ) { std::cerr << "usage\n"; return 1; }
  mockturtle::xag_network xag;
  if ( lorina::read_verilog( argv[1], mockturtle::verilog_reader( xag ) ) != lorina::return_code::success ) return 1;
  std::string pre = argv[2];
  auto xm = caterpillar::eval::compute_xag_metrics( xag );
  json out = {{"num_pis", xm.num_pis}, {"num_pos", xm.num_pos}, {"num_ands", xm.num_ands}};

  { // baseline
    caterpillar::xag_mapping_strategy st;
    tweedledum::netlist<caterpillar::stg_gate> circ;
    caterpillar::measurement_circuit mc;
    caterpillar::logic_network_synthesis_params ps; ps.mcirc = &mc;
    caterpillar::logic_network_synthesis( circ, xag, st, {}, ps );
    out["baseline"] = mj( caterpillar::eval::compute_circuit_metrics( circ, xm.num_pis, xm.num_pos, nullptr, 0 ) );
    std::ofstream f( pre + ".baseline.net" );
    f << "// qubits " << circ.num_qubits() << "\n";
    io_header( f, mc );
    bool bad = false;
    circ.foreach_cgate( [&]( auto const& n ) {
      auto const& g = n.gate;
      if ( g.num_targets() != 1 || g.operation() == tweedledum::gate_set::num_defined_ops ) { bad = true; return; }
      std::string op = g.is( tweedledum::gate_set::pauli_x ) ? "x" : g.is( tweedledum::gate_set::cx ) ? "cx"
                     : g.is( tweedledum::gate_set::mcx ) ? "mcx" : "other";
      f << op;
      for ( auto c : g.controls() ) f << " " << ( c.is_complemented() ? "!" : "" ) << c.index();
      f << " > " << g.targets()[0].index() << "\n";
    } );
    if ( bad ) out["baseline_dump_error"] = true;
  }
  auto run = [&]( caterpillar::proposal2_policy pol, std::string tag ) {
    caterpillar::proposal2_mapping_strategy st( pol );
    tweedledum::netlist<caterpillar::stg_gate> circ;
    caterpillar::measurement_circuit mc;
    caterpillar::logic_network_synthesis_params ps; ps.mcirc = &mc;
    caterpillar::logic_network_synthesis( circ, xag, st, {}, ps );
    out[tag] = mj( caterpillar::eval::compute_circuit_metrics( circ, xm.num_pis, xm.num_pos, &mc, 0 ) );
    std::ofstream f( pre + "." + tag + ".qasm" );
    io_header( f, mc );
    caterpillar::write_qasm_with_measurements( mc, f );
  };
  caterpillar::proposal2_policy e;
  e.enable_promoted_xor = false; e.enable_persistent_xor = false; e.enable_early_expand = false;
  e.enable_deg3_ccz_release = false; e.schedule_mode = "preserve_eager";
  run( e, "eager" );
  caterpillar::proposal2_policy h;
  h.enable_xor_mbu_gatekeeper = true; h.min_xor_chain_len = 3; h.gatekeeper_check_pin_loss = true;
  h.max_cz_pairs = 4; h.enable_persistent_xor = false; h.schedule_mode = "preserve_eager";
  run( h, "hybrid" );
  caterpillar::proposal2_policy d; // library default policy (closest to the thesis-era behaviour)
  run( d, "default" );
  std::ofstream( pre + ".metrics.json" ) << out.dump( 1 ) << "\n";
  return 0;
}
