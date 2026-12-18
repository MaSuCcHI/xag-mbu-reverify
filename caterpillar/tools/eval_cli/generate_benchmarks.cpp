#include <json.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/generators/arithmetic.hpp>
#include <mockturtle/io/write_verilog.hpp>
#include <mockturtle/networks/xag.hpp>

#include "../../test/test_xag.hpp"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{

mockturtle::xag_network make_xor_of_ands( uint32_t k )
{
  mockturtle::xag_network xag;
  std::vector<mockturtle::xag_network::signal> prod;
  for ( uint32_t i = 0; i < k; ++i )
  {
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    prod.push_back( xag.create_and( a, b ) );
  }
  auto acc = prod[0];
  for ( uint32_t i = 1; i < k; ++i )
  {
    acc = xag.create_xor( acc, prod[i] );
  }
  xag.create_po( acc );
  return mockturtle::cleanup_dangling( xag );
}

mockturtle::xag_network make_adder( uint32_t bits )
{
  mockturtle::xag_network xag;
  std::vector<mockturtle::xag_network::signal> a( bits ), b( bits );
  for ( uint32_t i = 0; i < bits; ++i )
    a[i] = xag.create_pi();
  for ( uint32_t i = 0; i < bits; ++i )
    b[i] = xag.create_pi();
  auto carry = xag.get_constant( false );
  mockturtle::carry_ripple_adder_inplace( xag, a, b, carry );
  for ( auto const& s : a )
    xag.create_po( s );
  xag.create_po( carry );
  return mockturtle::cleanup_dangling( xag );
}

mockturtle::xag_network make_comparator( uint32_t bits )
{
  mockturtle::xag_network xag;
  std::vector<mockturtle::xag_network::signal> a( bits ), b( bits );
  for ( uint32_t i = 0; i < bits; ++i )
    a[i] = xag.create_pi();
  for ( uint32_t i = 0; i < bits; ++i )
    b[i] = xag.create_pi();

  /* Ripple borrow comparator: lt = (A < B) */
  auto lt = xag.get_constant( false );
  for ( uint32_t i = 0; i < bits; ++i )
  {
    auto eq = !xag.create_xor( a[i], b[i] );
    auto ai_lt_bi = xag.create_and( !a[i], b[i] );
    auto keep = xag.create_and( eq, lt );
    lt = xag.create_xor( ai_lt_bi, keep );
  }
  xag.create_po( lt );
  return mockturtle::cleanup_dangling( xag );
}

mockturtle::xag_network make_multiplier( uint32_t bits )
{
  mockturtle::xag_network xag;
  std::vector<mockturtle::xag_network::signal> a( bits ), b( bits );
  for ( uint32_t i = 0; i < bits; ++i )
    a[i] = xag.create_pi();
  for ( uint32_t i = 0; i < bits; ++i )
    b[i] = xag.create_pi();
  auto prod = mockturtle::carry_ripple_multiplier( xag, a, b );
  for ( auto const& s : prod )
    xag.create_po( s );
  return mockturtle::cleanup_dangling( xag );
}

mockturtle::xag_network make_random_xag( uint32_t n_pis,
                                         uint32_t n_gates,
                                         uint32_t n_pos,
                                         double and_prob,
                                         uint32_t seed )
{
  std::mt19937 rng( seed );
  std::uniform_real_distribution<double> u01( 0.0, 1.0 );

  mockturtle::xag_network xag;
  std::vector<mockturtle::xag_network::signal> pool;
  for ( uint32_t i = 0; i < n_pis; ++i )
    pool.push_back( xag.create_pi() );

  for ( uint32_t g = 0; g < n_gates; ++g )
  {
    std::uniform_int_distribution<size_t> pick( 0, pool.size() - 1 );
    size_t i1 = pick( rng );
    size_t i2 = pick( rng );
    int tries = 0;
    while ( i2 == i1 && tries++ < 8 )
      i2 = pick( rng );

    auto s1 = pool[i1];
    auto s2 = pool[i2];
    if ( u01( rng ) < 0.25 )
      s1 = !s1;
    if ( u01( rng ) < 0.25 )
      s2 = !s2;

    auto out = ( u01( rng ) < and_prob ) ? xag.create_and( s1, s2 ) : xag.create_xor( s1, s2 );
    pool.push_back( out );
  }

  for ( uint32_t o = 0; o < n_pos; ++o )
  {
    size_t idx = ( pool.size() > o ) ? ( pool.size() - 1 - o ) : 0;
    xag.create_po( pool[idx] );
  }

  return mockturtle::cleanup_dangling( xag );
}

void save_benchmark( fs::path const& root_dir,
                     std::string const& tier,
                     std::string const& name,
                     std::string const& desc,
                     mockturtle::xag_network const& xag,
                     json& entries )
{
  fs::path rel_path = fs::path( tier ) / ( name + ".v" );
  fs::path full_path = root_dir / rel_path;
  fs::create_directories( full_path.parent_path() );

  mockturtle::write_verilog( xag, full_path.string() );

  entries.push_back( {
      {"name", name},
      {"tier", tier},
      {"path", rel_path.string()},
      {"description", desc}} );
}

} // namespace

int main( int argc, char** argv )
{
  fs::path out_dir = ( argc >= 2 ) ? fs::path( argv[1] ) : fs::path( "benchmarks" );
  fs::create_directories( out_dir );

  json entries = json::array();

  /* --- Tier A: Verification & Regression (small circuits, Q <= 14) --- */
  save_benchmark( out_dir, "tier_a_verify", "xor_of_ands_2", "Thesis Fig 4.10: x1x2 ^ x3x4", make_xor_of_ands( 2 ), entries );
  save_benchmark( out_dir, "tier_a_verify", "xor_of_ands_3", "Thesis Fig 4.5: x1x2 ^ x3x4 ^ x5x6", make_xor_of_ands( 3 ), entries );

  for ( uint32_t id = 1; id <= 21; ++id )
  {
    auto xag = mockturtle::cleanup_dangling( caterpillar::test::get_xag( id ) );
    if ( xag.num_pos() == 0 )
      continue;
    std::ostringstream oss;
    oss << "test_xag_" << std::setw( 2 ) << std::setfill( '0' ) << id;
    save_benchmark( out_dir, "tier_a_verify", oss.str(), "Standard caterpillar test_xag #" + std::to_string( id ), xag, entries );
  }

  for ( uint32_t i = 1; i <= 15; ++i )
  {
    auto xag = make_random_xag( 4 + ( i % 2 ), 8 + ( i % 5 ), 1 + ( i % 2 ), 0.45, 1000u + i );
    std::ostringstream oss;
    oss << "rand_small_" << std::setw( 2 ) << std::setfill( '0' ) << i;
    save_benchmark( out_dir, "tier_a_verify", oss.str(), "Fixed-seed small random XAG #" + std::to_string( i ), xag, entries );
  }

  /* --- Tier B: Arithmetic & Structured Circuits --- */
  save_benchmark( out_dir, "tier_b_arithmetic", "xor_of_ands_6", "6-term XOR of disjoint ANDs", make_xor_of_ands( 6 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "xor_of_ands_12", "12-term XOR of disjoint ANDs", make_xor_of_ands( 12 ), entries );

  save_benchmark( out_dir, "tier_b_arithmetic", "adder_8bit", "8-bit carry-ripple adder", make_adder( 8 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "adder_16bit", "16-bit carry-ripple adder", make_adder( 16 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "adder_32bit", "32-bit carry-ripple adder", make_adder( 32 ), entries );

  save_benchmark( out_dir, "tier_b_arithmetic", "comparator_8bit", "8-bit ripple comparator (A < B)", make_comparator( 8 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "comparator_16bit", "16-bit ripple comparator (A < B)", make_comparator( 16 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "comparator_32bit", "32-bit ripple comparator (A < B)", make_comparator( 32 ), entries );

  save_benchmark( out_dir, "tier_b_arithmetic", "multiplier_4bit", "4-bit carry-ripple multiplier", make_multiplier( 4 ), entries );
  save_benchmark( out_dir, "tier_b_arithmetic", "multiplier_8bit", "8-bit carry-ripple multiplier", make_multiplier( 8 ), entries );

  for ( uint32_t i = 1; i <= 5; ++i )
  {
    auto xag = make_random_xag( 14, 150 + 30 * i, 6, 0.42, 5000u + i );
    std::ostringstream oss;
    oss << "rand_med_" << std::setw( 2 ) << std::setfill( '0' ) << i;
    save_benchmark( out_dir, "tier_b_arithmetic", oss.str(), "Fixed-seed medium random XAG #" + std::to_string( i ), xag, entries );
  }

  json manifest = {
      {"version", "1.0"},
      {"description", "Cleaned XAG benchmark suite for caterpillar MBU qubit-reduction evaluation"},
      {"benchmarks", entries}};

  std::ofstream ofs( out_dir / "manifest.json" );
  ofs << manifest.dump( 2 ) << "\n";

  std::cout << "Generated " << entries.size() << " benchmarks in " << out_dir << "\n";
  return 0;
}
