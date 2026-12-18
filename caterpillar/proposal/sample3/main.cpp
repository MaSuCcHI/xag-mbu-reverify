#include <caterpillar/details/utils.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/xag_mapping_strategy.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>

#include <lorina/verilog.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/networks/netlist.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace caterpillar;
using namespace mockturtle;
using namespace tweedledum;

namespace
{

void evaluate_xag( xag_network const& xag,
                   std::string const& name,
                   std::ostream* csv_out,
                   std::string const& qasm_out_path,
                   bool run_verify )
{
  /* Baseline: XAG mapping strategy */
  xag_mapping_strategy xag_strategy;
  netlist<stg_gate> xag_circ;
  std::map<std::string, int> circ_info;
  xag_strategy.num_gate( xag, circ_info );
  logic_network_synthesis( xag_circ, xag, xag_strategy );
  auto [base_cnot, base_tcount, base_tdepth] = caterpillar::detail::qc_stats( xag_circ, false );

  /* Proposed strategy */
  proposal2_mapping_strategy proposal_strategy;
  netlist<stg_gate> proposal_circ;
  measurement_circuit mcirc;
  logic_network_synthesis_params ps;
  ps.mcirc = &mcirc;
  logic_network_synthesis( proposal_circ, xag, proposal_strategy, {}, ps );
  auto [prop_cnot, prop_tcount, prop_tdepth] = caterpillar::detail::qc_stats( proposal_circ, false );

  double q_ratio = ( xag_circ.num_qubits() > 0 )
                       ? static_cast<double>( proposal_circ.num_qubits() ) / xag_circ.num_qubits()
                       : 1.0;

  std::cout << std::left << std::setw( 32 ) << name
            << " | XAG: q=" << std::setw( 5 ) << xag_circ.num_qubits()
            << " T=" << std::setw( 6 ) << base_tcount
            << " Td=" << std::setw( 5 ) << base_tdepth
            << " | Prop: q=" << std::setw( 5 ) << proposal_circ.num_qubits()
            << " (" << std::fixed << std::setprecision( 2 ) << q_ratio << ")"
            << " T=" << std::setw( 6 ) << prop_tcount
            << " Td=" << std::setw( 5 ) << prop_tdepth;

  if ( run_verify && proposal_circ.num_qubits() <= 20 )
  {
    std::string err;
    bool ok = verify_measurement_circuit( mcirc, xag, &err );
    std::cout << " | verify=" << ( ok ? "PASS" : ( "FAIL(" + err + ")" ) );
  }
  std::cout << "\n";

  if ( csv_out )
  {
    *csv_out << name << ","
             << circ_info["input"] << "," << circ_info["output"] << "," << circ_info["and"] << ","
             << xag_circ.num_qubits() << "," << base_tcount << "," << base_tdepth << "," << base_cnot << ","
             << proposal_circ.num_qubits() << "," << prop_tcount << "," << prop_tdepth << "," << prop_cnot << "\n";
  }

  if ( !qasm_out_path.empty() )
  {
    std::ofstream qout( qasm_out_path );
    write_qasm_with_measurements( mcirc, qout );
    std::cout << "  -> Wrote OpenQASM 2.0 (with measurements) to " << qasm_out_path << "\n";
  }
}

void run_builtin_demo()
{
  std::cout << "=== Built-in Thesis Examples Demo ===\n";

  /* Fig. 4.1 - 4.10: (x0*x1 ^ x2*x3) & x4 */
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
    evaluate_xag( xag, "fig4_10_(x0x1^x2x3)&x4", nullptr, "", true );
  }

  /* Fig. 4.5: (x0*x1 ^ x2*x3 ^ x4*x5) & x6 */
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
    evaluate_xag( xag, "fig4_5_(x0x1^x2x3^x4x5)&x6", nullptr, "", true );
  }
}

} // namespace

int main( int argc, char* argv[] )
{
  if ( argc < 2 )
  {
    std::cout << "Usage:\n"
              << "  " << argv[0] << " <file.v | benchmark_dir> [--csv <out.csv>] [--qasm <out.qasm>] [--verify]\n\n";
    run_builtin_demo();
    return 0;
  }

  std::filesystem::path input_path = argv[1];
  std::string csv_path;
  std::string qasm_path;
  bool run_verify = false;

  for ( int i = 2; i < argc; ++i )
  {
    std::string arg = argv[i];
    if ( arg == "--csv" && i + 1 < argc )
      csv_path = argv[++i];
    else if ( arg == "--qasm" && i + 1 < argc )
      qasm_path = argv[++i];
    else if ( arg == "--verify" )
      run_verify = true;
  }

  std::ofstream csv_file;
  std::ostream* csv_ptr = nullptr;
  if ( !csv_path.empty() )
  {
    csv_file.open( csv_path );
    csv_file << "benchmark,inputs,outputs,ands,xag_qubits,xag_tcount,xag_tdepth,xag_cnot,"
             << "prop_qubits,prop_tcount,prop_tdepth,prop_cnot\n";
    csv_ptr = &csv_file;
  }

  std::vector<std::filesystem::path> files;
  if ( std::filesystem::is_directory( input_path ) )
  {
    for ( auto const& entry : std::filesystem::directory_iterator( input_path ) )
    {
      if ( entry.path().extension() == ".v" )
        files.push_back( entry.path() );
    }
    std::sort( files.begin(), files.end() );
  }
  else
  {
    files.push_back( input_path );
  }

  for ( auto const& f : files )
  {
    xag_network xag;
    auto rc = lorina::read_verilog( f.string(), mockturtle::verilog_reader( xag ) );
    if ( rc != lorina::return_code::success )
    {
      std::cerr << "[e] Failed to parse Verilog file: " << f << "\n";
      continue;
    }
    evaluate_xag( xag, f.filename().string(), csv_ptr, ( files.size() == 1 ? qasm_path : "" ), run_verify );
  }

  return 0;
}
