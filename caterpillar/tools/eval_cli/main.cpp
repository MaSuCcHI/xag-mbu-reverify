#include "circuit_metrics.hpp"

#include <caterpillar/optimization/mbu_xag_rewriting.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/xag_mapping_strategy.hpp>
#include <caterpillar/verification/measurement_circuit.hpp>

#include <json.hpp>
#include <lorina/aiger.hpp>
#include <lorina/verilog.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/io/aiger_reader.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <mockturtle/io/write_verilog.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/networks/netlist.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{

struct cli_options
{
  std::string input_path;
  std::string batch_path;
  std::string tier_filter;
  std::string strategy{"both"};   // xag | proposal2 | both
  std::string verify_mode{"auto"}; // auto | always | never
  uint32_t verify_max_qubits{14};
  bool cleanup{false};
  std::string policy_arg{"{}"};
  std::string output_path;
  std::string export_xag_path;
  std::string export_qasm_dir;
  bool compact{false};
};

void print_usage( char const* prog )
{
  std::cerr << "Usage:\n"
            << "  " << prog << " --input <file.v|file.aig> [options]\n"
            << "  " << prog << " --batch <manifest.json> [--tier tier_a,tier_b] [options]\n\n"
            << "Options:\n"
            << "  --strategy <xag|proposal2|both>   Synthesis strategy (default: both)\n"
            << "  --verify <auto|always|never>      Statevector MBU verification (default: auto, Q<=14)\n"
            << "  --verify-max-q <N>                Max qubits for auto verification (default: 14)\n"
            << "  --cleanup                         Run mockturtle::cleanup_dangling before synthesis\n"
            << "  --policy <json_str_or_path>       Policy JSON reserved for scheduling/rewriting\n"
            << "  --output <path>                   Write JSON result to file (default: stdout)\n"
            << "  --export-xag <out.v>              Normalize input (.v/.aig) to cleaned XAG Verilog and exit\n"
            << "  --export-qasm-dir <dir>           Export proposal OpenQASM 2.0 circuits into directory\n"
            << "  --compact                         Compact single-line JSON output\n";
}

bool load_xag_file( fs::path const& path, mockturtle::xag_network& xag, std::string& err )
{
  if ( !fs::exists( path ) )
  {
    err = "Input file not found: " + path.string();
    return false;
  }

  auto ext = path.extension().string();
  if ( ext == ".v" )
  {
    auto res = lorina::read_verilog( path.string(), mockturtle::verilog_reader( xag ) );
    if ( res != lorina::return_code::success )
    {
      err = "Failed to parse Verilog: " + path.string();
      return false;
    }
    return true;
  }
  else if ( ext == ".aig" )
  {
    auto res = lorina::read_aiger( path.string(), mockturtle::aiger_reader( xag ) );
    if ( res != lorina::return_code::success )
    {
      err = "Failed to parse AIGER: " + path.string();
      return false;
    }
    return true;
  }

  err = "Unsupported file extension: " + ext + " (expected .v or .aig)";
  return false;
}

json metrics_to_json( caterpillar::eval::circuit_metrics const& m )
{
  return json{
      {"qubits", m.qubits},
      {"ancillas", m.ancillas},
      {"toffoli_compute", m.toffoli_compute},
      {"toffoli_uncompute", m.toffoli_uncompute},
      {"t_count", m.t_count},
      {"t_count_unitary_4t", m.t_count_unitary_4t},
      {"t_count_unitary_7t", m.t_count_unitary_7t},
      {"t_depth", m.t_depth},
      {"cnot_count", m.cnot_count},
      {"measurements", m.measurements},
      {"m_count", m.m_count},
      {"m_depth", m.m_depth},
      {"cz_corrections", m.cz_corrections},
      {"max_cz_per_mbu", m.max_cz_per_mbu},
      {"ccz_corrections", m.ccz_corrections},
      {"t_count_exp_4t_ccz", m.t_count_exp_4t_ccz},
      {"t_count_exp_7t_ccz", m.t_count_exp_7t_ccz},
      {"t_count_worst_7t_ccz", m.t_count_worst_7t_ccz},
      {"ftqc_depth_r1", m.ftqc_depth_r1},
      {"spacetime_volume", m.spacetime_volume},
      {"ftqc_volume_r1", m.ftqc_volume_r1},
      {"exec_time_us_tau1", m.exec_time_us_tau1},
      {"exec_time_us_tau10", m.exec_time_us_tau10},
      {"exec_time_us_tau50", m.exec_time_us_tau50},
      {"exec_time_us_tau10_cz", m.exec_time_us_tau10_cz},
      {"vol_us_tau1", m.vol_us_tau1},
      {"vol_us_tau10", m.vol_us_tau10},
      {"vol_us_tau50", m.vol_us_tau50},
      {"vol_us_tau10_cz", m.vol_us_tau10_cz},
      {"active_volume_distill", m.active_volume_distill},
      {"active_volume_cultiv", m.active_volume_cultiv},
      {"active_volume_cultiv_worst", m.active_volume_cultiv_worst},
      {"runtime_ms", m.runtime_ms}};
}

struct rewrite_config
{
  bool enabled{false};
  caterpillar::mbu_rewrite_params params;
};

rewrite_config rewrite_from_json( json const& j )
{
  rewrite_config rc;
  if ( !j.is_object() )
    return rc;
  if ( j.count( "rewrite_xag" ) )
    rc.enabled = j.at( "rewrite_xag" ).get<bool>();
  if ( j.count( "rewrite_xor_reassoc" ) )
    rc.params.enable_xor_reassociation = j.at( "rewrite_xor_reassoc" ).get<bool>();
  if ( j.count( "rewrite_chain_order" ) )
    rc.params.enable_chain_local_order = j.at( "rewrite_chain_order" ).get<bool>();
  if ( j.count( "rewrite_and_factor" ) )
    rc.params.enable_and_factoring = j.at( "rewrite_and_factor" ).get<bool>();
  return rc;
}

caterpillar::proposal2_policy policy_from_json( json const& j )
{
  caterpillar::proposal2_policy pol;
  if ( !j.is_object() )
    return pol;
  if ( j.count( "avoid_critical_path" ) )
    pol.avoid_critical_path = j.at( "avoid_critical_path" ).get<bool>();
  if ( j.count( "min_slack" ) )
    pol.min_slack = j.at( "min_slack" ).get<uint32_t>();
  if ( j.count( "max_cone_size" ) )
    pol.max_cone_size = j.at( "max_cone_size" ).get<uint32_t>();
  if ( j.count( "max_cz_pairs" ) )
    pol.max_cz_pairs = j.at( "max_cz_pairs" ).get<uint32_t>();
  if ( j.count( "enable_promoted_xor" ) )
    pol.enable_promoted_xor = j.at( "enable_promoted_xor" ).get<bool>();
  if ( j.count( "enable_persistent_xor" ) )
    pol.enable_persistent_xor = j.at( "enable_persistent_xor" ).get<bool>();
  if ( j.count( "enable_early_expand" ) )
    pol.enable_early_expand = j.at( "enable_early_expand" ).get<bool>();
  if ( j.count( "enable_deg3_ccz_release" ) )
    pol.enable_deg3_ccz_release = j.at( "enable_deg3_ccz_release" ).get<bool>();
  if ( j.count( "deg3_off_critical_only" ) )
    pol.deg3_off_critical_only = j.at( "deg3_off_critical_only" ).get<bool>();
  if ( j.count( "schedule_mode" ) )
    pol.schedule_mode = j.at( "schedule_mode" ).get<std::string>();
  if ( j.count( "enable_xor_mbu_gatekeeper" ) )
    pol.enable_xor_mbu_gatekeeper = j.at( "enable_xor_mbu_gatekeeper" ).get<bool>();
  if ( j.count( "min_xor_chain_len" ) )
    pol.min_xor_chain_len = j.at( "min_xor_chain_len" ).get<uint32_t>();
  if ( j.count( "gatekeeper_check_pin_loss" ) )
    pol.gatekeeper_check_pin_loss = j.at( "gatekeeper_check_pin_loss" ).get<bool>();
  if ( j.count( "enable_cost_model_fallback" ) )
    pol.enable_cost_model_fallback = j.at( "enable_cost_model_fallback" ).get<bool>();
  return pol;
}

json evaluate_single( std::string const& name,
                      std::string const& tier,
                      fs::path const& path,
                      cli_options const& opt,
                      caterpillar::proposal2_policy const& policy,
                      rewrite_config const& rw_cfg )
{
  json res;
  res["benchmark"] = name;
  res["tier"] = tier;
  res["path"] = path.string();

  mockturtle::xag_network raw_xag;
  std::string load_err;
  if ( !load_xag_file( path, raw_xag, load_err ) )
  {
    res["error"] = load_err;
    return res;
  }

  mockturtle::xag_network xag = opt.cleanup ? mockturtle::cleanup_dangling( raw_xag ) : raw_xag;
  auto xm = caterpillar::eval::compute_xag_metrics( xag );
  res["input_xag"] = {
      {"num_pis", xm.num_pis},
      {"num_pos", xm.num_pos},
      {"num_ands", xm.num_ands},
      {"num_xors", xm.num_xors},
      {"and_depth", xm.and_depth}};

  bool run_base = ( opt.strategy == "xag" || opt.strategy == "both" );
  bool run_prop = ( opt.strategy == "proposal2" || opt.strategy == "both" );

  caterpillar::eval::circuit_metrics base_m;
  caterpillar::eval::circuit_metrics eager_m;
  caterpillar::eval::circuit_metrics prop_m;
  caterpillar::measurement_circuit eager_mcirc;

  /* Apply XAG rewriting fairly to ALL strategies when enabled */
  mockturtle::xag_network work_xag = rw_cfg.enabled ? caterpillar::mbu_aware_xag_rewrite( xag, rw_cfg.params ) : xag;

  if ( run_base )
  {
    auto t0 = std::chrono::steady_clock::now();
    caterpillar::xag_mapping_strategy xag_strategy;
    tweedledum::netlist<caterpillar::stg_gate> xag_circ;
    caterpillar::logic_network_synthesis( xag_circ, work_xag, xag_strategy );
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>( t1 - t0 ).count();

    base_m = caterpillar::eval::compute_circuit_metrics( xag_circ, xm.num_pis, xm.num_pos, nullptr, ms );
    res["baseline"] = metrics_to_json( base_m );

    /* Fair primary baseline: eager single-AND 0T-MBU (no XOR-MBU folding, same schedule_mode) */
    auto te0 = std::chrono::steady_clock::now();
    caterpillar::proposal2_policy eager_pol;
    eager_pol.enable_promoted_xor = false;
    eager_pol.enable_persistent_xor = false;
    eager_pol.enable_early_expand = false;
    eager_pol.enable_deg3_ccz_release = false;
    eager_pol.schedule_mode = policy.schedule_mode;
    caterpillar::proposal2_mapping_strategy eager_strategy( eager_pol );
    tweedledum::netlist<caterpillar::stg_gate> eager_circ;
    eager_mcirc = caterpillar::measurement_circuit{};
    caterpillar::logic_network_synthesis_params eps;
    eps.mcirc = &eager_mcirc;
    caterpillar::logic_network_synthesis( eager_circ, work_xag, eager_strategy, {}, eps );
    auto te1 = std::chrono::steady_clock::now();
    double ems = std::chrono::duration<double, std::milli>( te1 - te0 ).count();

    eager_m = caterpillar::eval::compute_circuit_metrics( eager_circ, xm.num_pis, xm.num_pos, &eager_mcirc, ems );
    res["eager_baseline"] = metrics_to_json( eager_m );
  }

  if ( run_prop )
  {
    auto t0 = std::chrono::steady_clock::now();
    caterpillar::proposal2_mapping_strategy prop_strategy( policy );
    tweedledum::netlist<caterpillar::stg_gate> prop_circ;
    caterpillar::measurement_circuit mcirc;
    caterpillar::logic_network_synthesis_params ps;
    ps.mcirc = &mcirc;
    caterpillar::logic_network_synthesis( prop_circ, work_xag, prop_strategy, {}, ps );
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>( t1 - t0 ).count();

    prop_m = caterpillar::eval::compute_circuit_metrics( prop_circ, xm.num_pis, xm.num_pos, &mcirc, ms );
    bool rolled_back = false;
    if ( run_base && policy.enable_cost_model_fallback &&
         ( prop_m.qubits > eager_m.qubits || prop_m.vol_us_tau10_cz > eager_m.vol_us_tau10_cz + 1e-6 ) )
    {
      prop_m = eager_m;
      mcirc = eager_mcirc;
      rolled_back = true;
    }
    res["proposal"] = metrics_to_json( prop_m );
    if ( policy.enable_cost_model_fallback )
      res["fallback_to_eager"] = rolled_back;

    if ( !opt.export_qasm_dir.empty() )
    {
      fs::path qdir( opt.export_qasm_dir );
      fs::create_directories( qdir );
      std::ofstream qfs( qdir / ( name + ".qasm" ) );
      caterpillar::write_qasm_with_measurements( mcirc, qfs );
    }

    /* Verification */
    json ver;
    bool should_verify = false;
    if ( opt.verify_mode == "always" )
    {
      should_verify = true;
    }
    else if ( opt.verify_mode == "auto" )
    {
      should_verify = ( prop_m.qubits <= opt.verify_max_qubits );
    }

    if ( !should_verify )
    {
      ver["status"] = ( opt.verify_mode == "never" ) ? "skipped_disabled" : "skipped_large";
    }
    else
    {
      std::string err_msg;
      bool ok = caterpillar::verify_measurement_circuit( mcirc, xag, &err_msg );
      ver["status"] = ok ? "pass" : "fail";
      if ( !ok )
      {
        ver["error"] = err_msg;
      }
    }

    if ( run_base )
    {
      int64_t t_diff = static_cast<int64_t>( prop_m.t_count ) - static_cast<int64_t>( base_m.t_count );
      ver["zero_t_overhead"] = ( t_diff <= 0 );

      double q_red_pct = ( base_m.qubits > 0 )
                             ? 100.0 * ( static_cast<double>( base_m.qubits ) - static_cast<double>( prop_m.qubits ) ) /
                                   static_cast<double>( base_m.qubits )
                             : 0.0;
      double td_ratio = ( base_m.t_depth > 0 )
                            ? static_cast<double>( prop_m.t_depth ) / static_cast<double>( base_m.t_depth )
                            : 1.0;
      double vol_ratio = ( base_m.spacetime_volume > 0 )
                             ? static_cast<double>( prop_m.spacetime_volume ) / static_cast<double>( base_m.spacetime_volume )
                             : 1.0;
      double md_ratio = ( base_m.m_depth > 0 )
                            ? static_cast<double>( prop_m.m_depth ) / static_cast<double>( base_m.m_depth )
                            : 1.0;
      double ftqc_d_ratio = ( base_m.ftqc_depth_r1 > 0 )
                                ? static_cast<double>( prop_m.ftqc_depth_r1 ) / static_cast<double>( base_m.ftqc_depth_r1 )
                                : 1.0;
      double ftqc_vol_ratio = ( base_m.ftqc_volume_r1 > 0 )
                                  ? static_cast<double>( prop_m.ftqc_volume_r1 ) / static_cast<double>( base_m.ftqc_volume_r1 )
                                  : 1.0;

      double v1_ratio = ( base_m.vol_us_tau1 > 0.0 ) ? ( prop_m.vol_us_tau1 / base_m.vol_us_tau1 ) : 1.0;
      double v10_ratio = ( base_m.vol_us_tau10 > 0.0 ) ? ( prop_m.vol_us_tau10 / base_m.vol_us_tau10 ) : 1.0;
      double v50_ratio = ( base_m.vol_us_tau50 > 0.0 ) ? ( prop_m.vol_us_tau50 / base_m.vol_us_tau50 ) : 1.0;
      double av_d_ratio = ( base_m.active_volume_distill > 0.0 ) ? ( prop_m.active_volume_distill / base_m.active_volume_distill ) : 1.0;
      double av_c_ratio = ( base_m.active_volume_cultiv > 0.0 ) ? ( prop_m.active_volume_cultiv / base_m.active_volume_cultiv ) : 1.0;
      double av_cw_ratio = ( base_m.active_volume_cultiv_worst > 0.0 ) ? ( prop_m.active_volume_cultiv_worst / base_m.active_volume_cultiv_worst ) : 1.0;
      double t1_ratio = ( base_m.exec_time_us_tau1 > 0.0 ) ? ( prop_m.exec_time_us_tau1 / base_m.exec_time_us_tau1 ) : 1.0;
      double t10_ratio = ( base_m.exec_time_us_tau10 > 0.0 ) ? ( prop_m.exec_time_us_tau10 / base_m.exec_time_us_tau10 ) : 1.0;
      double t50_ratio = ( base_m.exec_time_us_tau50 > 0.0 ) ? ( prop_m.exec_time_us_tau50 / base_m.exec_time_us_tau50 ) : 1.0;

      res["delta"] = {
          {"qubit_diff", static_cast<int64_t>( prop_m.qubits ) - static_cast<int64_t>( base_m.qubits )},
          {"qubit_reduction_pct", q_red_pct},
          {"t_count_diff", t_diff},
          {"t_depth_ratio", td_ratio},
          {"m_depth_ratio", md_ratio},
          {"ftqc_depth_r1_ratio", ftqc_d_ratio},
          {"volume_ratio", vol_ratio},
          {"ftqc_volume_r1_ratio", ftqc_vol_ratio},
          {"time_ratio_tau1", t1_ratio},
          {"time_ratio_tau10", t10_ratio},
          {"time_ratio_tau50", t50_ratio},
          {"vol_ratio_tau1", v1_ratio},
          {"vol_ratio_tau10", v10_ratio},
          {"vol_ratio_tau50", v50_ratio},
          {"vol_ratio_tau10_cz", ( base_m.vol_us_tau10_cz > 0.0 ) ? ( prop_m.vol_us_tau10_cz / base_m.vol_us_tau10_cz ) : 1.0},
          {"av_distill_ratio", av_d_ratio},
          {"av_cultiv_ratio", av_c_ratio},
          {"av_cultiv_worst_ratio", av_cw_ratio}};

      res["delta_vs_eager"] = {
          {"qubit_diff", static_cast<int64_t>( prop_m.qubits ) - static_cast<int64_t>( eager_m.qubits )},
          {"qubit_reduction_pct", ( eager_m.qubits > 0 ) ? 100.0 * ( static_cast<double>( eager_m.qubits ) - static_cast<double>( prop_m.qubits ) ) / static_cast<double>( eager_m.qubits ) : 0.0},
          {"t_count_diff", static_cast<int64_t>( prop_m.t_count ) - static_cast<int64_t>( eager_m.t_count )},
          {"t_depth_ratio", ( eager_m.t_depth > 0 ) ? static_cast<double>( prop_m.t_depth ) / static_cast<double>( eager_m.t_depth ) : 1.0},
          {"vol_ratio_tau1", ( eager_m.vol_us_tau1 > 0.0 ) ? ( prop_m.vol_us_tau1 / eager_m.vol_us_tau1 ) : 1.0},
          {"vol_ratio_tau10", ( eager_m.vol_us_tau10 > 0.0 ) ? ( prop_m.vol_us_tau10 / eager_m.vol_us_tau10 ) : 1.0},
          {"vol_ratio_tau50", ( eager_m.vol_us_tau50 > 0.0 ) ? ( prop_m.vol_us_tau50 / eager_m.vol_us_tau50 ) : 1.0},
          {"vol_ratio_tau10_cz", ( eager_m.vol_us_tau10_cz > 0.0 ) ? ( prop_m.vol_us_tau10_cz / eager_m.vol_us_tau10_cz ) : 1.0},
          {"av_distill_ratio", ( eager_m.active_volume_distill > 0.0 ) ? ( prop_m.active_volume_distill / eager_m.active_volume_distill ) : 1.0},
          {"av_cultiv_ratio", ( eager_m.active_volume_cultiv > 0.0 ) ? ( prop_m.active_volume_cultiv / eager_m.active_volume_cultiv ) : 1.0}};
    }

    res["verification"] = ver;
  }

  return res;
}

std::set<std::string> split_csv( std::string const& s )
{
  std::set<std::string> out;
  std::stringstream ss( s );
  std::string item;
  while ( std::getline( ss, item, ',' ) )
  {
    if ( !item.empty() )
      out.insert( item );
  }
  return out;
}

json parse_policy( std::string const& arg )
{
  if ( fs::exists( arg ) )
  {
    std::ifstream ifs( arg );
    return json::parse( ifs );
  }
  return json::parse( arg );
}

} // namespace

int main( int argc, char** argv )
{
  cli_options opt;

  for ( int i = 1; i < argc; ++i )
  {
    std::string arg = argv[i];
    if ( arg == "--input" && i + 1 < argc )
      opt.input_path = argv[++i];
    else if ( arg == "--batch" && i + 1 < argc )
      opt.batch_path = argv[++i];
    else if ( arg == "--tier" && i + 1 < argc )
      opt.tier_filter = argv[++i];
    else if ( arg == "--strategy" && i + 1 < argc )
      opt.strategy = argv[++i];
    else if ( arg == "--verify" && i + 1 < argc )
      opt.verify_mode = argv[++i];
    else if ( arg == "--verify-max-q" && i + 1 < argc )
      opt.verify_max_qubits = static_cast<uint32_t>( std::stoul( argv[++i] ) );
    else if ( arg == "--cleanup" )
      opt.cleanup = true;
    else if ( arg == "--policy" && i + 1 < argc )
      opt.policy_arg = argv[++i];
    else if ( arg == "--output" && i + 1 < argc )
      opt.output_path = argv[++i];
    else if ( arg == "--export-xag" && i + 1 < argc )
      opt.export_xag_path = argv[++i];
    else if ( arg == "--export-qasm-dir" && i + 1 < argc )
      opt.export_qasm_dir = argv[++i];
    else if ( arg == "--compact" )
      opt.compact = true;
    else if ( arg == "--help" || arg == "-h" )
    {
      print_usage( argv[0] );
      return 0;
    }
    else
    {
      std::cerr << "Unknown argument: " << arg << "\n";
      print_usage( argv[0] );
      return 1;
    }
  }

  if ( opt.input_path.empty() && opt.batch_path.empty() )
  {
    print_usage( argv[0] );
    return 1;
  }

  json policy_json;
  try
  {
    policy_json = parse_policy( opt.policy_arg );
  }
  catch ( std::exception const& e )
  {
    std::cerr << "Invalid --policy JSON: " << e.what() << "\n";
    return 1;
  }

  if ( !opt.export_xag_path.empty() )
  {
    if ( opt.input_path.empty() )
    {
      std::cerr << "--export-xag requires --input <file.v|file.aig>\n";
      return 1;
    }
    mockturtle::xag_network raw_xag;
    std::string err;
    if ( !load_xag_file( fs::path( opt.input_path ), raw_xag, err ) )
    {
      std::cerr << err << "\n";
      return 1;
    }
    auto cleaned = mockturtle::cleanup_dangling( raw_xag );
    fs::path ep( opt.export_xag_path );
    if ( ep.has_parent_path() )
      fs::create_directories( ep.parent_path() );
    mockturtle::write_verilog( cleaned, ep.string() );
    auto xm = caterpillar::eval::compute_xag_metrics( cleaned );
    json info = {
        {"exported", ep.string()},
        {"num_pis", xm.num_pis},
        {"num_pos", xm.num_pos},
        {"num_ands", xm.num_ands},
        {"num_xors", xm.num_xors},
        {"and_depth", xm.and_depth}};
    std::cout << info.dump( 2 ) << "\n";
    return 0;
  }

  json out;
  if ( !opt.input_path.empty() )
  {
    fs::path p( opt.input_path );
    auto parsed_policy = policy_from_json( policy_json );
    auto parsed_rw = rewrite_from_json( policy_json );
    out = evaluate_single( p.stem().string(), "single", p, opt, parsed_policy, parsed_rw );
    out["policy"] = policy_json;
  }
  else
  {
    fs::path manifest_path( opt.batch_path );
    if ( !fs::exists( manifest_path ) )
    {
      std::cerr << "Manifest not found: " << manifest_path << "\n";
      return 1;
    }

    std::ifstream ifs( manifest_path );
    json manifest = json::parse( ifs );
    fs::path base_dir = manifest_path.parent_path();
    auto allowed_tiers = split_csv( opt.tier_filter );

    auto parsed_policy = policy_from_json( policy_json );
    auto parsed_rw = rewrite_from_json( policy_json );
    json results = json::array();
    for ( auto const& entry : manifest.at( "benchmarks" ) )
    {
      std::string tier = entry.at( "tier" ).get<std::string>();
      if ( !allowed_tiers.empty() && allowed_tiers.count( tier ) == 0 )
        continue;

      std::string name = entry.at( "name" ).get<std::string>();
      fs::path bpath = base_dir / entry.at( "path" ).get<std::string>();
      results.push_back( evaluate_single( name, tier, bpath, opt, parsed_policy, parsed_rw ) );
    }

    out = {
        {"manifest", manifest_path.string()},
        {"strategy", opt.strategy},
        {"policy", policy_json},
        {"results", results}};
  }

  int indent = opt.compact ? -1 : 2;
  if ( !opt.output_path.empty() )
  {
    fs::path op( opt.output_path );
    if ( op.has_parent_path() )
      fs::create_directories( op.parent_path() );
    std::ofstream ofs( op );
    ofs << out.dump( indent ) << "\n";
  }
  else
  {
    std::cout << out.dump( indent ) << "\n";
  }

  return 0;
}
