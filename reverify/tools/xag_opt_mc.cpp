// Heavy MC-oriented XAG optimisation incl. resubstitution_minmc_withDC (missing from the
// late-stage package's xag_opt_heavy.cpp).  Usage: xag_opt_mc <in.v> <out.v> [rounds]
#include <lorina/verilog.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/algorithms/cut_rewriting.hpp>
#include <mockturtle/algorithms/node_resynthesis/xag_npn.hpp>
#include <mockturtle/algorithms/refactoring.hpp>
#include <mockturtle/algorithms/xag_optimization.hpp>
#include <mockturtle/algorithms/xag_resub_withDC.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <mockturtle/io/write_verilog.hpp>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include <mockturtle/views/fanout_view.hpp>
#include <iostream>
namespace mt = mockturtle;
static uint32_t ands( mt::xag_network const& x ) { uint32_t c = 0; x.foreach_gate( [&]( auto n ) { c += x.is_and( n ); } ); return c; }
int main( int argc, char** argv )
{
  mt::xag_network xag;
  if ( argc < 3 || lorina::read_verilog( argv[1], mt::verilog_reader( xag ) ) != lorina::return_code::success ) return 1;
  int rounds = argc > 3 ? std::atoi( argv[3] ) : 3;
  int steps = argc > 4 ? std::atoi( argv[4] ) : 31; // bitmask: 1 constfanin 2 dc 4 mcresub 8 refactor 16 cutrw
  xag = mt::cleanup_dangling( xag );
  auto before = ands( xag );
  mt::xag_npn_resynthesis<mt::xag_network> resyn;
  for ( int i = 0; i < rounds; ++i )
  {
    if ( steps & 1 ) xag = mt::xag_constant_fanin_optimization( xag );
    if ( steps & 2 ) xag = mt::xag_dont_cares_optimization( xag );
    if ( steps & 4 ) {
      mt::resubstitution_params ps; ps.max_pis = 8; ps.max_inserts = 2;
      mt::resubstitution_minmc_withDC( xag, ps );
      xag = mt::cleanup_dangling( xag );
    }
    if ( steps & 8 ) { mt::refactoring_params rp; rp.max_pis = 4; // xag_npn_resynthesis handles <= 4 inputs (default 6 aborts)
      mt::refactoring( xag, resyn, rp ); xag = mt::cleanup_dangling( xag ); }
    if ( steps & 16 ) { mt::cut_rewriting_params cp; cp.cut_enumeration_ps.cut_size = 4; // npn db is 4-input
      xag = mt::cut_rewriting( xag, resyn, cp ); }
    xag = mt::cleanup_dangling( xag );
  }
  std::cout << before << " -> " << ands( xag ) << " ANDs\n";
  mt::write_verilog( xag, argv[2] );
}
